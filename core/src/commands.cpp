#include <akriti/subd.hpp>
#include <akriti/commands.hpp>
#include <akriti/calc.hpp>
#include <akriti/tessellate.hpp>
#include <akriti/work.hpp>
#include <cstring>
#include <akriti/history.hpp>
#include <akriti/mesh.hpp>

#include "curve_chain.hpp"

#include <BRepGProp_Face.hxx>
#include <BRepTools.hxx>
#include <TopoDS.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_IndexedDataMapOfShapeListOfShape.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <akriti/geometry.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <set>
#include <sstream>

namespace ak {

namespace {
AnalysisDisplay shownAnalysis;
}
void setAnalysisDisplay(AnalysisDisplay display) { shownAnalysis = std::move(display); }
const AnalysisDisplay& analysisDisplay() { return shownAnalysis; }

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool parseDouble(const std::string& s, double& out);

namespace {
std::string plainNumber(double v) {
  char b[40];
  std::snprintf(b, sizeof b, "%.15g", v);
  return b;
}
// What Enter answers: sizes written in mm are given in the file's unit.
std::string defaultOf(const InputSpec& in, LengthUnit units) {
  if (!in.lengthDefault || units == LengthUnit::Millimetre) return in.defaultValue;
  double mm = 0;
  if (!parseDouble(in.defaultValue, mm)) return in.defaultValue;
  char b[40];
  std::snprintf(b, sizeof b, "%.6g", mm / unitToMm(units));
  return b;
}
}  // namespace

bool parseDouble(const std::string& s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  out = std::strtod(s.c_str(), &end);
  return end && *end == '\0';
}

// Options each command was last used with, for the next run in this session.
std::map<std::string, OptionValues>& rememberedOptions() {
  static std::map<std::string, OptionValues> m;
  return m;
}

// The number last answered at a prompt that has a usual value, offered next time in its place.
std::map<std::string, std::string>& rememberedNumbers() {
  static std::map<std::string, std::string> m;
  return m;
}
std::string numberKey(const CommandDef& def, const InputSpec& in, LengthUnit units) {
  return def.name + "|" + in.prompt + "|" + std::to_string(int(units));
}

// A question whose answer is worth keeping: not one that asks to delete something or to give up work, so that
// Enter never does that just because it was asked for once.
bool remembersChoice(const InputSpec& in) {
  if (lower(in.prompt).find("delete") != std::string::npos || lower(in.prompt).find("remove") != std::string::npos) return false;
  return std::find(in.choices.begin(), in.choices.end(), "Cancel") == in.choices.end();
}

// The command whose name is nearest a misspelt one: at most two letters out. "" when none is.
std::string closestCommand(const std::string& typed) {
  const std::string want = lower(typed);
  if (want.size() < 3) return "";
  std::string best;
  std::size_t least = 3;
  for (const std::string& name : CommandRegistry::instance().complete("", Persona::All)) {
    const std::string have = lower(name);
    if (have.size() + 2 < want.size() || want.size() + 2 < have.size()) continue;
    std::vector<std::size_t> row(have.size() + 1);
    for (std::size_t j = 0; j <= have.size(); ++j) row[j] = j;
    for (std::size_t i = 1; i <= want.size(); ++i) {
      std::size_t corner = row[0];
      row[0] = i;
      for (std::size_t j = 1; j <= have.size(); ++j) {
        const std::size_t above = row[j];
        row[j] = std::min({above + 1, row[j - 1] + 1, corner + (want[i - 1] == have[j - 1] ? 0 : 1)});
        corner = above;
      }
    }
    if (row[have.size()] < least) least = row[have.size()], best = name;
  }
  return best;
}

std::string bare(std::string t) {  // scripts may write _Copy=_Yes
  while (!t.empty() && (t[0] == '_' || t[0] == '-')) t.erase(t.begin());
  return t;
}

// A flow's names and options travel with its answers in the history record, as one last text.
const char* const kFlowMark = "#flow\x1f";
std::string planeText(const Plane& p) {
  std::ostringstream os;
  os.precision(17);
  for (auto& v : {p.origin, p.xAxis, p.yAxis}) os << v.x << ' ' << v.y << ' ' << v.z << ' ';
  return os.str();
}
Plane planeFrom(const std::string& t) {
  std::istringstream is(t);
  Plane p;
  for (auto* v : {&p.origin, &p.xAxis, &p.yAxis}) is >> v->x >> v->y >> v->z;
  return is ? p : Plane{};
}
std::string packFlow(const std::vector<std::string>& keys, const OptionValues& options) {
  std::string s = kFlowMark;
  for (auto& k : keys) s += k + "\x1e";
  for (auto& [k, v] : options) s += "\x1f" + k + "\x1e" + v;
  return s;
}
bool unpackFlow(std::vector<InputValue>& values, std::vector<std::string>& keys, OptionValues& options) {
  if (values.empty()) return false;
  auto* t = std::get_if<std::string>(&values.back());
  const std::string mark = kFlowMark;
  if (!t || t->rfind(mark, 0) != 0) return false;
  std::string rest = t->substr(mark.size());
  values.pop_back();
  bool first = true;
  for (std::size_t a = 0; a <= rest.size();) {
    std::size_t b = rest.find('\x1f', a);
    if (b == std::string::npos) b = rest.size();
    std::string part = rest.substr(a, b - a);
    if (first) {
      for (std::size_t i = 0, j; (j = part.find('\x1e', i)) != std::string::npos; i = j + 1) keys.push_back(part.substr(i, j - i));
      first = false;
    } else if (auto e = part.find('\x1e'); e != std::string::npos) {
      options[part.substr(0, e)] = part.substr(e + 1);
    }
    a = b + 1;
  }
  return true;
}

// Shapes drawn from a point stand on the plane that point was picked on, whichever view is clicked next.
bool keepsFirstPlane(const CommandDef& d) {
  if (d.inputs.empty() || d.inputs[0].kind != InputKind::Point) return false;
  for (const char* g : {"Curves", "Surfaces", "Solids", "Mesh", "SubD"})
    if (d.group == g) return true;
  return false;
}

// The value of an option that a plain word stands for, or nothing.
std::string valueNamed(const OptionSpec& o, const std::string& tok, bool byStart) {
  const std::string t = lower(bare(tok));
  double d;
  if (o.kind == OptionSpec::Number) return parseDouble(tok, d) ? tok : "";
  if (o.kind != OptionSpec::Toggle && o.kind != OptionSpec::List) return "";
  for (auto& v : o.values)
    if (lower(v) == t) return v;
  for (auto& [old, now] : o.sameAs)
    if (lower(old) == t) return now;
  if (byStart && !t.empty())
    for (auto& v : o.values)
      if (lower(v).rfind(t, 0) == 0) return v;
  return "";
}

// Does a word name an option of a prompt, whole or by its start or its letter?
bool namesOption(const std::vector<OptionSpec>& options, const std::string& tok) {
  const std::string t = bare(tok), name = lower(t.substr(0, t.find('=')));
  if (name.empty()) return false;
  if (name.size() == 1) {
    const std::vector<int> letters = optionLetters(options);
    for (std::size_t i = 0; i < letters.size(); ++i)
      if (letters[i] >= 0 && char(std::tolower((unsigned char)options[i].name[std::size_t(letters[i])])) == name[0]) return true;
  }
  for (auto& o : options)
    if (lower(o.name).rfind(name, 0) == 0) return true;
  return false;
}

}  // namespace

void forgetRememberedOptions() { rememberedOptions().clear(); }

std::map<std::string, std::string> rememberedSettings() {
  std::map<std::string, std::string> out;
  auto keep = [&](const std::string& key, const std::string& value) {
    // The settings file is one "key=value" a line.
    if (key.find_first_of("=\n\r") == std::string::npos && value.find_first_of("\n\r") == std::string::npos) out[key] = value;
  };
  for (auto& [command, options] : rememberedOptions())
    for (auto& [name, value] : options) keep("last.option|" + command + "|" + name, value);
  for (auto& [key, value] : rememberedNumbers()) keep("last.number|" + key, value);
  return out;
}

void restoreRemembered(const std::map<std::string, std::string>& settings) {
  for (auto& [key, value] : settings) {
    if (key.rfind("last.option|", 0) == 0) {
      const std::size_t bar = key.find('|', 12);
      if (bar != std::string::npos) rememberedOptions()[key.substr(12, bar - 12)][key.substr(bar + 1)] = value;
    } else if (key.rfind("last.number|", 0) == 0)
      rememberedNumbers()[key.substr(12)] = value;
  }
}

std::vector<int> optionLetters(const std::vector<OptionSpec>& options) {
  std::vector<int> at(options.size(), -1);
  std::string taken;
  // First letters first, so that an option keeps the obvious one, then capitals, then any letter.
  for (int round = 0; round < 3; ++round)
    for (std::size_t i = 0; i < options.size(); ++i) {
      if (at[i] >= 0) continue;
      const std::string& n = options[i].name;
      bool first = true;
      for (std::size_t k = 0; k < n.size(); ++k) {
        const unsigned char c = n[k];
        if (!std::isalpha(c)) continue;
        const bool fits = round == 0 ? first : round == 1 ? std::isupper(c) != 0 : true;
        first = false;
        const char l = char(std::tolower(c));
        if (fits && taken.find(l) == std::string::npos) {
          at[i] = int(k), taken += l;
          break;
        }
        if (round == 0) break;
      }
    }
  return at;
}

const char* personaName(Persona p) {
  switch (p) {
    case Persona::Draft: return "Draft";
    case Persona::Model: return "Model";
    case Persona::Bim: return "BIM";
    case Persona::Structural: return "Structural";
    default: return "All";
  }
}

std::vector<std::string> splitArgs(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (char c : line) {
    // After a figure, " is the mark for inches (4'6"), not the start of a quoted name.
    if (c == '"' && !(!quoted && !cur.empty() && (std::isdigit((unsigned char)cur.back()) || cur.back() == '.' || cur.back() == '\''))) {
      quoted = !quoted;
      continue;
    }
    if (!quoted && std::isspace((unsigned char)c)) {
      if (!cur.empty()) out.push_back(cur), cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) out.push_back(cur);
  return out;
}

std::optional<Vec3> parsePoint(const std::string& textIn, const Plane& cplaneIn, const std::optional<Vec3>& last, LengthUnit units) {
  std::string t = textIn;
  bool rel = false, world = false;
  // @ or r: from the last point. w: world axes. They can be combined (rw, wr).
  while (!t.empty()) {
    if (t[0] == '@' || t[0] == 'r' || t[0] == 'R') rel = true;
    else if (t[0] == 'w' || t[0] == 'W') world = true;
    else break;
    t = t.substr(1);
  }
  const Plane cp = world ? Plane::worldXY() : cplaneIn;
  Vec3 base = rel && last ? *last : cp.origin;
  if (t == "0") return base;
  constexpr double kDeg = 3.14159265358979323846 / 180.0;
  // Parts apart at the commas and at the < that are not inside brackets (atan2(1,2) is one part).
  std::vector<std::string> parts{""};
  std::string marks;
  int depth = 0;
  for (char c : t) {
    if (c == '(') ++depth;
    if (c == ')') --depth;
    if (depth == 0 && (c == ',' || c == '<')) {
      marks += c;
      parts.emplace_back();
    } else {
      parts.back() += c;
    }
  }
  auto len = [&](const std::string& s, double& out) { return parseLengthText(s, units, out); };
  auto ang = [&](const std::string& s, double& out) {
    if (parseDouble(s, out)) return true;
    const auto a = calc::angle(s);
    if (a) out = *a;
    return bool(a);
  };
  auto planar = [&](double d, double a, double z) {
    return base + cp.xAxis * (d * std::cos(a * kDeg)) + cp.yAxis * (d * std::sin(a * kDeg)) + cp.normal() * z;
  };
  double d, a, b, z = 0;
  if (marks == "<" || marks == "<,") {
    // Surveyor: distance<N30d22'54"W
    const std::string& s = parts[1];
    if (s.size() > 2 && std::strchr("NnSs", s.front()) && std::strchr("EeWw", s.back())) {
      if (!len(parts[0], d) || !ang(s.substr(1, s.size() - 2), a) || (parts.size() > 2 && !len(parts[2], z))) return std::nullopt;
      const bool north = s.front() == 'N' || s.front() == 'n', east = s.back() == 'E' || s.back() == 'e';
      return planar(d, north ? (east ? 90 - a : 90 + a) : (east ? 270 + a : 270 - a), z);
    }
    // Polar: distance<angle, with a height after a comma.
    if (!len(parts[0], d) || !ang(s, a) || (parts.size() > 2 && !len(parts[2], z))) return std::nullopt;
    return planar(d, a, z);
  }
  if (marks == "<<") {  // spherical: distance<angle in the plane<angle up from it
    if (!len(parts[0], d) || !ang(parts[1], a) || !ang(parts[2], b)) return std::nullopt;
    return planar(d * std::cos(b * kDeg), a, d * std::sin(b * kDeg));
  }
  if (marks == ",<") {  // x,y<angle up from the plane
    double x, y;
    if (!len(parts[0], x) || !len(parts[1], y) || !ang(parts[2], b) || std::abs(b) >= 90) return std::nullopt;
    z = std::hypot(x, y) * std::tan(b * kDeg);
    return rel ? base + cp.xAxis * x + cp.yAxis * y + cp.normal() * z : cp.toWorld(x, y, z);
  }
  if (marks != "," && marks != ",,") return std::nullopt;
  std::vector<double> v;
  for (const std::string& part : parts) {
    double n;
    if (!len(part, n)) return std::nullopt;
    v.push_back(n);
  }
  double w = v.size() == 3 ? v[2] : 0.0;
  if (rel) return base + cp.xAxis * v[0] + cp.yAxis * v[1] + cp.normal() * w;
  // Absolute coordinates are on the construction plane (world when the cplane is world XY).
  return cp.toWorld(v[0], v[1], w);
}

// ---- context ---------------------------------------------------------------------

Vec3 CommandContext::point(std::size_t i) const {
  if (i < values_.size()) {
    if (auto* p = std::get_if<Vec3>(&values_[i])) return *p;
    if (auto* ps = std::get_if<std::vector<Vec3>>(&values_[i]); ps && !ps->empty()) return ps->front();
  }
  throw GeometryError("missing point");
}

std::vector<Vec3> CommandContext::points(std::size_t i) const {
  if (i < values_.size()) {
    if (auto* ps = std::get_if<std::vector<Vec3>>(&values_[i])) return *ps;
    if (auto* p = std::get_if<Vec3>(&values_[i])) return {*p};
  }
  return {};
}

double CommandContext::number(std::size_t i) const {
  if (i < values_.size()) {
    if (auto* d = std::get_if<double>(&values_[i])) return *d;
    if (auto* s = std::get_if<std::string>(&values_[i])) {
      double v;
      if (parseDouble(*s, v)) return v;
    }
  }
  throw GeometryError("missing number");
}

std::string CommandContext::text(std::size_t i) const {
  if (i < values_.size()) {
    if (auto* s = std::get_if<std::string>(&values_[i])) return *s;
    if (auto* d = std::get_if<double>(&values_[i])) {
      std::ostringstream os;
      os << *d;
      return os.str();
    }
  }
  return {};
}

std::vector<ObjectId> CommandContext::objects(std::size_t i) const {
  if (i < values_.size())
    if (auto* o = std::get_if<std::vector<ObjectId>>(&values_[i])) return *o;
  return {};
}

// ---- answers by name ----------------------------------------------------------------

const InputValue* Answers::find(const std::string& key) const {
  for (std::size_t i = keys_.size(); i-- > 0;)
    if (keys_[i] == key && i < values_.size()) return &values_[i];
  return nullptr;
}
bool Answers::isNumber(const std::string& key) const {
  auto* v = find(key);
  return v && std::holds_alternative<double>(*v);
}
bool Answers::isPoint(const std::string& key) const {
  auto* v = find(key);
  return v && std::holds_alternative<Vec3>(*v);
}
Vec3 Answers::point(const std::string& key) const {
  if (auto* v = find(key))
    if (auto* p = std::get_if<Vec3>(v)) return *p;
  throw GeometryError("missing point");
}
std::vector<Vec3> Answers::points(const std::string& key) const {
  if (auto* v = find(key)) {
    if (auto* ps = std::get_if<std::vector<Vec3>>(v)) return *ps;
    if (auto* p = std::get_if<Vec3>(v)) return {*p};
  }
  return {};
}
double Answers::number(const std::string& key) const {
  if (auto* v = find(key))
    if (auto* d = std::get_if<double>(v)) return *d;
  throw GeometryError("missing number");
}
std::string Answers::text(const std::string& key) const {
  if (auto* v = find(key))
    if (auto* t = std::get_if<std::string>(v)) return *t;
  return {};
}
std::vector<ObjectId> Answers::objects(const std::string& key) const {
  if (auto* v = find(key))
    if (auto* o = std::get_if<std::vector<ObjectId>>(v)) return *o;
  return {};
}
ObjectId Answers::object(const std::string& key) const {
  auto o = objects(key);
  if (o.empty()) throw GeometryError("missing object");
  return o.front();
}
namespace {
std::string pickKey(ObjectId id) { return "\x01pick" + std::to_string(id); }  // kept among the options, so history has it too
std::string endKey(std::size_t input, ObjectId id) { return "\x01end" + std::to_string(input) + ":" + std::to_string(id); }
std::string pointKey(std::size_t input, std::size_t k) { return "\x01on" + std::to_string(input) + "." + std::to_string(k); }

std::optional<Vec3> endPicked(const Document& doc, const OptionValues& options, std::size_t input, ObjectId id) {
  auto it = options.find(endKey(input, id));
  if (it == options.end()) return std::nullopt;
  const Chain k(shapeOfRef(doc, id));
  return k.point(it->second == "1" ? k.end() : 0);
}
ObjectId objectAtPoint(const OptionValues& options, std::size_t input, std::size_t k) {
  auto it = options.find(pointKey(input, k));
  return it == options.end() ? kNoObject : ObjectId(std::strtoull(it->second.c_str(), nullptr, 10));
}
}
std::optional<Vec3> Answers::pickedEnd(const std::string& key) const {
  for (std::size_t i = keys_.size(); i-- > 0;)
    if (keys_[i] == key) return endPicked(doc, options_, i, object(key));
  return std::nullopt;
}
ObjectId Answers::pointObject(const std::string& key, std::size_t k) const {
  for (std::size_t i = keys_.size(); i-- > 0;)
    if (keys_[i] == key) return objectAtPoint(options_, i, k);
  return kNoObject;
}
std::optional<Vec3> CommandContext::pickedEnd(std::size_t i) const { return endPicked(doc_, options_, i, object(i)); }
// The command is run on a copy of the model, and what it would add is what is shown.
void CommandContext::tryOut(const std::function<void(CommandContext&)>& run, CommandPreview& out) {
  Document scratch;
  scratch.editState("Preview", [&](Document::State& s) { s = doc_.state(); });
  CommandContext c(scratch, cplane_, values_, {});
  c.options_ = options_, c.keys_ = keys_, c.startCPlane_ = startCPlane_, c.view_ = view_;
  run(c);
  std::set<ObjectId> shown(c.created.begin(), c.created.end());
  for (auto id : scratch.objectIds())   // changed where it stands
    if (auto before = doc_.get(id); !before || !scratch.get(id)->shape.IsEqual(before->shape)) shown.insert(id);
  for (auto id : shown)
    if (auto o = scratch.get(id); o && !o->shape.IsNull()) out.shapes.push_back(o->shape);
}

ObjectId CommandContext::pointObject(std::size_t i, std::size_t k) const { return objectAtPoint(options_, i, k); }
std::optional<Vec3> Answers::picked(ObjectId id) const {
  auto it = options_.find(pickKey(id));
  if (it == options_.end()) return std::nullopt;
  Vec3 p;
  return std::sscanf(it->second.c_str(), "%lf %lf %lf", &p.x, &p.y, &p.z) == 3 ? std::optional<Vec3>(p) : std::nullopt;
}
void CommandSession::pickedAt(ObjectId id, const Vec3& p) {
  char b[128];
  std::snprintf(b, sizeof b, "%.17g %.17g %.17g", p.x, p.y, p.z);
  if (!def_) return;
  options_[pickKey(id)] = b;
  // Which end of a curve that is stays true when the curve is moved or changed later (history).
  try {
    const TopoDS_Shape s = shapeOfRef(doc_, id);
    options_.erase(endKey(answered(), id));
    if (TopExp_Explorer(s, TopAbs_FACE).More() || !TopExp_Explorer(s, TopAbs_EDGE).More()) return;
    const Chain k(s);
    if (!k.closed()) options_[endKey(answered(), id)] = k.length(0, k.nearest(p)) > 0.5 * k.length() ? "1" : "0";
  } catch (const std::exception&) {  // no curve
  }
}
std::string Answers::opt(const std::string& name) const {
  auto it = options_.find(name);
  return it == options_.end() ? std::string() : it->second;
}
double Answers::num(const std::string& name, double otherwise) const {
  double d;
  return parseDouble(opt(name), d) ? d : otherwise;
}

std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>> surfaceEdgesOf(const Document& doc, const std::vector<ObjectId>& ids) {
  std::vector<std::pair<TopoDS_Shape, TopoDS_Shape>> out;
  for (auto id : ids) {
    if (!isEdgeRef(id)) continue;
    const TopoDS_Shape edge = shapeOfRef(doc, id);
    TopTools_IndexedDataMapOfShapeListOfShape of;
    TopExp::MapShapesAndAncestors(doc.get(refObject(id))->shape, TopAbs_EDGE, TopAbs_FACE, of);
    if (of.Contains(edge) && !of.FindFromKey(edge).IsEmpty()) out.push_back({edge, of.FindFromKey(edge).First()});
  }
  return out;
}

TopoDS_Shape shapeOfRef(const Document& doc, ObjectId id) {
  auto o = doc.get(refObject(id));
  if (!o) throw GeometryError("object " + std::to_string(refObject(id)) + " is gone");
  if (!isSubRef(id)) return o->subd && o->subd->cage.flat ? subd::smoothShape(*o) : o->shape.get();   // flat is only a look
  if (auto m = mesh::of(o->shape)) {
    const auto t = mesh::topologyOf(o->shape);
    const int i = refEdge(id) - 1, n = isFaceRef(id) ? int(m->f.size()) : isVertexRef(id) ? t->count() : int(t->edges.size());
    if (i < 0 || i >= n) throw GeometryError("the mesh " + std::to_string(refObject(id)) + " has no such part");
    if (isFaceRef(id)) return mesh::faceShape(*m, i);
    return isVertexRef(id) ? geom::point(m->v[t->first[i]]).shape : mesh::edgeShape(*m, *t, i);
  }
  if (isVertexRef(id)) throw GeometryError("only meshes have vertices to pick");
  if (isFaceRef(id)) {
    TopTools_IndexedMapOfShape faces;
    TopExp::MapShapes(o->shape, TopAbs_FACE, faces);
    int f = refFace(id);
    if (f < 1 || f > faces.Extent())
      throw GeometryError("object " + std::to_string(refObject(id)) + " has no face " + std::to_string(f));
    return faces(f);
  }
  TopTools_IndexedMapOfShape edges;
  TopExp::MapShapes(o->shape, TopAbs_EDGE, edges);
  int e = refEdge(id);
  if (e < 1 || e > edges.Extent()) throw GeometryError("object " + std::to_string(refObject(id)) + " has no edge " + std::to_string(e));
  return edges(e);
}

std::vector<TopoDS_Shape> CommandContext::shapes(std::size_t i) const {
  std::vector<TopoDS_Shape> out;
  for (auto id : objects(i)) out.push_back(shapeOfRef(doc_, id));
  return out;
}

ObjectId CommandContext::object(std::size_t i) const {
  auto o = objects(i);
  if (o.empty()) throw GeometryError("missing object");
  return o.front();
}

bool CommandContext::has(std::size_t i) const {
  return i < values_.size() && !std::holds_alternative<std::monostate>(values_[i]);
}

ObjectId CommandContext::addResult(const NamedShape& s, const std::string& name) {
  Object o;
  o.shape = s.shape;
  o.names = s.names;
  o.name = name;
  o.layer = doc_.state().currentLayer;
  ObjectId id = doc_.add(std::move(o));
  created.push_back(id);
  return id;
}

// ---- registry ----------------------------------------------------------------------

CommandRegistry& CommandRegistry::instance() {
  static CommandRegistry reg;
  static std::once_flag once;
  std::call_once(once, [] { registerBuiltinCommands(reg); });
  return reg;
}

void CommandRegistry::add(CommandDef def) {
  // Commands whose picture while the last answer is being given is simply what they would make or change.
  // Only ones that do nothing but work on the model: they are run on a copy of it.
  static const std::set<std::string> shownByRunning{
      // surfaces and solids
      "Patch", "RailRevolve", "DraftCurve", "HandleCurve", "Drape", "Fin", "Ribbon", "DevLoft", "ExtrudeCrvToPoint", "ExtrudeSrfToPoint",
      "ExtrudeCrvTapered", "ExtrudeSrfTapered", "ExtrudeSrfAlongCrv", "ExtrudeCrvAlongCrv", "ExtrudeAlong", "Boss", "Rib",
      "BlendEdge", "Shell", "PushPull", "FoldFace", "MoveEdge", "MoveUntrimmedEdge", "MoveUntrimmedFace", "Slab",
      "ConnectSrf", "CutPlane", "FitSrf", "RebuildUV", "Rebuild", "RibbonOffset", "TweenSurfaces", "VariableOffsetSrf",
      "VariableFilletSrf", "VariableChamferSrf", "VariableBlendSrf", "FilletSrfCrv", "FilletSrf", "ChamferSrf", "SplitByPlane", "SplitEdge", "SrfSeam",
      // holes
      "PlaceHole", "RevolvedHole", "MoveHole", "CopyHole", "RotateHole", "MirrorHole", "ArrayHole", "ArrayHolePolar",
      // curves and control points
      "BlendCrv", "ChangeDegree", "CSec", "Contour", "Section", "SectionZ", "CurveThroughSrfControlPt", "DeleteSubCrv",
      "EndBulge", "ExtractSubCrv", "SubCrv", "Fair", "FilletCorners", "FilletCrv", "FitCrv", "InsertControlPoint",
      "InsertEditPoint", "InsertKink", "InsertKnot", "InsertLineIntoCrv", "ModifyRadius", "MoveCrv", "MoveUVN",
      "OffsetCrvOnSrf", "OffsetMultiple", "OffsetNormal", "ShortPath", "Smooth", "Weight", "ArraySrf",
      "Divide", "Parabola", "Hyperbola", "Conic", "Spiral", "Catenary",
      // meshes and SubD
      "OffsetMesh", "ExtrudeMesh", "MultiPipe", "Weld", "Unweld", "SubdivideMesh", "TriangulateNonPlanarQuads",
      "AlignVertices", "SplitMeshEdge", "ShrinkWrap", "ReduceMesh", "CollapseMeshFacesByArea", "CollapseMeshFacesByAspectRatio",
      "CollapseMeshFacesByEdgeLength", "ExtractConnectedMeshFaces", "ExtractMeshFacesByArea",
      "ExtractMeshFacesByAspectRatio", "ExtractMeshFacesByDraftAngle", "ExtractMeshFacesByEdgeLength",
      // drawing by points and sizes
      "3DFace", "Bounce", "ClosestPt", "Column", "Convert", "CrvSeam", "DrapePt", "ExtractCurvatureGraph", "ExtractIsocurve",
      "FixedLengthCrvEdit", "HBar", "InfinitePlane", "JoinEdge", "MeshTrim", "Parabola3Pt", "Paraboloid", "Point", "PointGrid",
      "PointCloudContour", "PointCloudSection", "PointsFromUV", "RebuildCrvNonUniform", "ReducePointCloud", "ReducePolyline",
      "RemoveControlPoint", "RemoveKnot", "RemoveMicroEdges", "SetSurfaceTangent", "SimplifyCrv", "SphereTangentToThreeSurfaces",
      "SrfControlPtGrid", "SrfPt", "SrfPtGrid", "Symmetry", "Taper", "TruncatedPyramid", "Wall"};
  if (!def.preview && shownByRunning.count(def.name))
    def.preview = [run = def.run, next = def.next, inputs = def.inputs](CommandContext& c, CommandPreview& out) {
      // Only once every answer is there.
      if (next) {
        if (next(c.a())) return;
      } else
        for (std::size_t i = 0; i < inputs.size(); ++i)
          if (!c.has(i) || (inputs[i].kind == InputKind::Objects && c.objects(i).empty())) return;
      c.tryOut(run, out);
    };
  std::string key = lower(def.name);
  for (auto& a : def.aliases) aliases_[lower(a)] = key;
  byName_[key] = std::move(def);
}

const CommandDef* CommandRegistry::find(const std::string& n) const {
  std::string k = lower(n);
  auto it = byName_.find(k);
  if (it != byName_.end()) return &it->second;
  auto a = aliases_.find(k);
  if (a != aliases_.end()) return &byName_.at(a->second);
  return nullptr;
}

std::vector<std::string> CommandRegistry::complete(const std::string& prefix, Persona persona) const {
  std::vector<std::string> out;
  std::string p = lower(prefix);
  for (auto& [k, d] : byName_)
    if (k.rfind(p, 0) == 0 && (d.persona & persona)) out.push_back(d.name);
  if (out.empty())  // fall back to "contains"
    for (auto& [k, d] : byName_)
      if (k.find(p) != std::string::npos && (d.persona & persona)) out.push_back(d.name);
  return out;
}

std::vector<const CommandDef*> CommandRegistry::all() const {
  std::vector<const CommandDef*> v;
  for (auto& [k, d] : byName_) v.push_back(&d);
  return v;
}

// ---- session -----------------------------------------------------------------------

void forgetCommandOptions() { rememberedOptions().clear(); }

CommandSession::CommandSession(Document& doc, std::function<void(const std::string&)> print)
    : doc_(doc), print_(std::move(print)) {}

const InputSpec* CommandSession::currentInput() const {
  if (status_ != Status::Collecting || !def_) return nullptr;
  if (def_->next) return step_ ? &*step_ : nullptr;
  if (index_ >= def_->inputs.size()) return nullptr;
  return &def_->inputs[index_];
}

std::string CommandSession::prompt() const {
  auto* in = currentInput();
  if (!in) return "Command";
  std::string p = in->prompt;
  if (in->kind == InputKind::Point && wantOption_.empty()) {
    using K = PointMod::Kind;
    const auto n = mod_.points.size();
    if (pointModWantsObject())
      return mod_.kind == K::OnSurface ? "Surface to stay on" : mod_.kind == K::OnMesh ? "Mesh to stay on" : "Curve for it";
    if (mod_.kind == K::Percent && !mod_.percent) return "Percent of the curve's length";
    if (mod_.kind == K::Between && !mod_.ready) return n ? "Second point to go between" : "First point to go between";
    if (mod_.kind == K::From && !mod_.ready) return "Point to measure from";
    if (mod_.kind == K::Along && !mod_.ready) return n ? "Second point of the line" : "Start of the line to go along";
    if (mod_.kind == K::AlongParallel && !mod_.ready) return n == 0 ? "Start of the line to go beside" : n == 1 ? "End of that line" : "Start point";
    if ((mod_.kind == K::PerpFrom || mod_.kind == K::TanFrom) && !mod_.ready) return "Point on the curve";
    if (const std::string need = filterNeeds(); !need.empty()) p += " (point for " + need + ")";
  }
  if (!wantOption_.empty()) {
    for (auto& o : in->options)
      if (o.name == wantOption_) {
        p = o.label.empty() ? o.name : o.label;
        if (o.kind == OptionSpec::List)
          for (std::size_t i = 0; i < o.values.size(); ++i) p += (i ? "/" : " (") + o.values[i];
        return p + (o.kind == OptionSpec::List ? ")" : "") + " <" + options_.at(o.name) + ">";
      }
  }
  if (in->kind == InputKind::Choice && !in->choices.empty()) {
    p += " (";
    for (std::size_t i = 0; i < in->choices.size(); ++i) p += (i ? "/" : "") + in->choices[i];
    p += ")";
  }
  if (in->kind == InputKind::Number && (in->measure == InputSpec::Measure::Angle || in->measure == InputSpec::Measure::Ratio) && lastPoint_)
    p += refPoint_ ? ", or click the second reference point" : ", or click the first reference point";
  if (in->repeat) p += in->kind == InputKind::Objects ? ". Enter when done" : ". Enter when done";
  if (!in->defaultValue.empty()) {
    // A size read off the drawing (97.222222222) is shown short; Enter still gives all of it.
    std::string shown = usual(*in);
    if (double d; (in->kind == InputKind::Number || in->kind == InputKind::Point) && shown.size() > 9 && parseDouble(shown, d)) {
      char b[40];
      std::snprintf(b, sizeof b, "%.7g", d);
      shown = b;
    }
    p += " <" + shown + ">";
  }
  return p;
}

CommandSession::Status CommandSession::start(const std::string& line) {
  ++stamp_;
  spareEnter_ = false;
  auto args = splitArgs(line);
  if (args.empty()) {
    // Enter on an empty line repeats the last command, like Rhino.
    if (lastName_.empty()) return status_;
    args.push_back(lastName_);
  }
  // Rhino's macros write _Line (the English name), -Loft (no window) and !Line (stop what runs first).
  if (args.size() > 1 && args[0] == "!") args.erase(args.begin());
  const CommandDef* def = CommandRegistry::instance().find(args[0]);
  if (const auto b = args[0].find_first_not_of("!_-'"); !def && b != std::string::npos && b > 0)
    def = CommandRegistry::instance().find(args[0].substr(b));
  if (!def) {
    const std::string near = closestCommand(args[0]);
    say("Unknown command: " + args[0] + (near.empty() ? "" : " (did you mean " + near + "?)"));
    status_ = Status::Failed;
    return status_;
  }
  def_ = def;
  lastName_ = def->name;
  values_.assign(def->next ? 0 : def->inputs.size(), std::monostate{});
  keys_.clear();
  options_.clear();
  step_.reset();
  wantOption_.clear();
  wordsUsed_ = 0;
  previewFor_.clear();
  mod_ = {}, filterNext_ = filterHave_ = 0;
  startCPlane_ = cplane;
  heldCPlane_.reset();
  index_ = 0;
  repeatPoints_.clear();
  repeatObjects_.clear();
  created_.clear();
  preselected_.clear();
  // A new command starts free: no rubber band or ortho lock from the last command's
  // point. Typed relative input (r5,0 or @5,0) may still start from it.
  if (lastPoint_) anchor_ = lastPoint_;
  lastPoint_.reset();
  refPoint_.reset();
  status_ = Status::Collecting;
  if (def->next) {
    refreshStep();
    // Options may stand anywhere on the line: read them before an answer can run the command.
    std::erase_if(args, [&](const std::string& t) { return t.find('=') != std::string::npos && optionToken(t); });
  }
  const InputSpec* first = currentInput();
  // Objects selected before the command count as the first object input, unless the
  // line itself names objects (scripts: "BooleanDifference #1 enter #2").
  auto looksLikeObjects = [](const std::string& t) {
    std::string l = lower(t);
    return (!t.empty() && t[0] == '#') || l == "all" || l == "last" || l == "sel" || l == "selected";
  };
  bool namesObjects = args.size() > 1 && looksLikeObjects(args[1]);
  if (!namesObjects && first && first->kind == InputKind::Objects && !first->fresh && !doc_.selection().empty()) {
    // In the order they were picked. A prompt for one object takes the first that fits and leaves the
    // rest to the object prompts after it: the rail, then the profile.
    std::vector<ObjectId> sel = doc_.selectionInOrder();
    for (bool again = false; first && first->kind == InputKind::Objects && !first->fresh; again = true) {
      std::vector<ObjectId> take;
      for (auto id : sel)
        if (auto o = doc_.get(id); o && (!first->filter || first->filter(*o))) take.push_back(id);
      const std::size_t one = std::size_t(std::max(1, first->minCount));
      const bool some = !first->repeat && take.size() > one;
      if (some) take.resize(one);
      if ((int)take.size() < first->minCount || (again && take.empty())) break;
      if (again && def->next && !first->options.empty()) {
        // Not the last answer: its options (a radius) could not be set any more.
        repeatObjects_ = take;
        const bool more = promptAfterList().has_value();
        repeatObjects_.clear();
        if (!more) break;
      }
      preselected_.insert(preselected_.end(), take.begin(), take.end());
      store(take);
      if (!some) break;
      std::erase_if(sel, [&](ObjectId id) { return std::find(take.begin(), take.end(), id) != take.end(); });
      skipUnasked();
      first = currentInput();
    }
  }
  wordsFollow_ = true;
  feedTokens(args, 1);
  if (args.size() > 1 && lineAnswersAll()) return enter();
  if (status_ == Status::Collecting) return advance();
  return status_;
}

// Pass over inputs that the answers so far make pointless (InputSpec::when).
void CommandSession::skipUnasked() {
  while (def_ && index_ < def_->inputs.size() &&
         ((def_->inputs[index_].when && !def_->inputs[index_].when(values_)) || (def_->inputs[index_].byLineOnly && !lineGoesOn_)))
    ++index_;
}

CommandSession::Status CommandSession::advance() {
  if (status_ != Status::Collecting) return status_;
  skipUnasked();
  if (!currentInput() && !moreTyped_) return execute();
  return status_;
}

// Keep an answer and move to the next prompt.
bool CommandSession::refusesNumber(const InputSpec& in, double value) {
  if (!in.check || scripted_ || replaying_) return false;  // a script that is wrong fails as a whole
  const std::string why = in.check(value);
  if (!why.empty()) say(why);
  return !why.empty();
}

// What Enter answers at a prompt: what was last answered there, else the usual value. Scripts always
// get the usual one, so that a script does the same every time.
std::string CommandSession::usual(const InputSpec& in) const {
  if (in.fixedDefault) return in.defaultValue;
  if (def_ && !scripted_ && !replaying_ && in.kind == InputKind::Choice && remembersChoice(in)) {
    const auto it = rememberedNumbers().find(numberKey(*def_, in, doc_.state().units));
    if (it != rememberedNumbers().end() && std::find(in.choices.begin(), in.choices.end(), it->second) != in.choices.end()) return it->second;
  }
  if (def_ && !scripted_ && !replaying_ && (in.kind == InputKind::Number || in.kind == InputKind::Integer)) {
    const auto it = rememberedNumbers().find(numberKey(*def_, in, doc_.state().units));
    if (it != rememberedNumbers().end()) return it->second;
  }
  return defaultOf(in, doc_.state().units);
}

void CommandSession::store(InputValue v) {
  ++stamp_;
  if (const std::string* word = std::get_if<std::string>(&v); word && !scripted_ && !replaying_)
    if (const InputSpec* in = def_->next ? (step_ ? &*step_ : nullptr) : &def_->inputs[index_];
        in && in->kind == InputKind::Choice && !in->fixedDefault && remembersChoice(*in))
      rememberedNumbers()[numberKey(*def_, *in, doc_.state().units)] = *word;
  if (const double* d = std::get_if<double>(&v); d && !scripted_ && !replaying_)
    if (const InputSpec* in = def_->next ? (step_ ? &*step_ : nullptr) : &def_->inputs[index_];
        in && (in->kind == InputKind::Number || in->kind == InputKind::Integer) && !in->defaultValue.empty()) {
      char b[40];
      std::snprintf(b, sizeof b, "%.10g", *d);
      rememberedNumbers()[numberKey(*def_, *in, doc_.state().units)] = b;
    }
  if (!def_->next) {
    values_[index_++] = std::move(v);
    return;
  }
  keys_.push_back(step_ ? step_->key : "");
  values_.push_back(std::move(v));
  repeatPoints_.clear();
  repeatObjects_.clear();
  step_.reset();
  refreshStep();
}

bool CommandSession::refreshStep() {
  if (!def_ || !def_->next) return false;
  for (int guard = 0; guard < 8; ++guard) {
    // Points of a list still being picked count too, under "pending".
    std::vector<std::string> keys = keys_;
    std::vector<InputValue> values = values_;
    if (!repeatPoints_.empty()) keys.push_back("pending"), values.push_back(repeatPoints_);
    std::optional<InputSpec> n;
    try {
      n = def_->next(Answers(doc_, workPlane(), keys, values, options_, startCPlane_, view));
    } catch (const std::exception& e) {
      say(def_->name + ": " + e.what());
      status_ = Status::Failed;
      step_.reset();
      return true;
    }
    if (step_ && !repeatPoints_.empty() && (!n || n->key != step_->key)) {
      // An option ended the list (Close, Done): its points are the answer.
      keys_.push_back(step_->key);
      values_.push_back(repeatPoints_);
      repeatPoints_.clear();
      step_.reset();
      continue;
    }
    // Options new at this prompt start with the value last used, else their own.
    bool fresh = false;
    if (n) {
      const auto& kept = rememberedOptions()[def_->name];
      for (auto& o : n->options) {
        if (options_.count(o.name)) continue;
        std::string v = o.value;
        if (auto it = kept.find(o.name); !scripted_ && o.remember && it != kept.end()) v = it->second;
        options_[o.name] = v;
        fresh = true;
      }
    }
    if (fresh) continue;  // the prompt may depend on them
    step_ = std::move(n);
    return !step_;
  }
  return !step_;
}

std::vector<OptionSpec> CommandSession::options() const {
  std::vector<OptionSpec> out;
  auto* in = currentInput();
  if (!in) return out;
  for (auto o : in->options) {
    if (o.quiet) continue;
    if (auto it = options_.find(o.name); it != options_.end()) o.value = it->second;
    out.push_back(o);
  }
  return out;
}

bool CommandSession::setOption(const std::string& name, const std::string& valueIn) {
  auto* in = currentInput();
  if (!in) return false;
  for (auto& o : in->options) {
    if (lower(o.name) != lower(name)) continue;
    std::string value = o.kind == OptionSpec::Text ? valueIn : bare(valueIn);
    if (o.kind == OptionSpec::Number && valueIn.find('-') < valueIn.find_first_of("0123456789.")) value = "-" + value;   // a minus sign, not a script's dash
    if (o.kind == OptionSpec::Toggle || o.kind == OptionSpec::List) {
      std::string found;
      for (auto& v : o.values)
        if (lower(v) == lower(value)) found = v;
      for (auto& [old, now] : o.sameAs)
        if (found.empty() && lower(old) == lower(value)) found = now;
      for (auto& v : o.values)
        if (found.empty() && !value.empty() && lower(v).rfind(lower(value), 0) == 0) found = v;
      if (found.empty() && o.kind == OptionSpec::Toggle)
        found = lower(value) == "on" || lower(value) == "true" ? o.values.back() : lower(value) == "off" || lower(value) == "false" ? o.values.front() : "";
      if (found.empty()) {
        say(o.name + " can be " + [&] {
          std::string l;
          for (std::size_t i = 0; i < o.values.size(); ++i) l += (i ? ", " : "") + o.values[i];
          return l;
        }());
        return true;
      }
      value = found;
    } else if (o.kind == OptionSpec::Number) {
      double d;
      if (!parseDouble(value, d)) {
        if (!parseLengthText(value, doc_.state().units, d)) {
          say(o.name + " needs a number");
          return true;
        }
        value = plainNumber(d);
      }
    } else if (o.kind == OptionSpec::Action) {
      value = value.empty() ? "On" : value;
    }
    std::string key = o.name;
    options_[key] = value;
    wantOption_.clear();
    refreshStep();
    return true;
  }
  return false;
}

bool CommandSession::pressOption(const std::string& name) {
  auto* in = currentInput();
  if (!in) return false;
  for (auto& o : in->options) {
    if (lower(o.name) != lower(name)) continue;
    if (o.kind == OptionSpec::Action) {
      if (lower(o.name) == "undo" && !repeatPoints_.empty()) {
        repeatPoints_.pop_back();
        lastPoint_ = repeatPoints_.empty() ? std::optional<Vec3>{} : std::optional<Vec3>{repeatPoints_.back()};
        refreshStep();
        return true;
      }
      setOption(o.name, "On");
      advance();  // an action can finish the command (Close)
    } else if (o.kind == OptionSpec::Toggle) {
      // One not yet set stands at its own value.
      const auto set = options_.find(o.name);
      setOption(o.name, (set == options_.end() ? o.value : set->second) == o.values.front() ? o.values.back() : o.values.front());
    } else {
      wantOption_ = o.name;
    }
    return true;
  }
  return false;
}

bool CommandSession::takeBack() {
  auto* in = currentInput();
  if (status_ != Status::Collecting || !in) return false;
  if (in->kind == InputKind::Point && in->repeat && !repeatPoints_.empty()) {
    repeatPoints_.pop_back();
    lastPoint_ = repeatPoints_.empty() ? std::optional<Vec3>{} : std::optional<Vec3>{repeatPoints_.back()};
    refreshStep();
    return true;
  }
  for (auto& o : in->options)
    if (lower(o.name) == "undo") return pressOption(o.name);
  return false;
}

bool CommandSession::selectInside(const std::string& line) {
  auto* in = currentInput();
  if (status_ != Status::Collecting || !in) return false;
  auto args = splitArgs(line);
  if (args.empty()) return false;
  const std::string word = bare(args[0]);
  for (auto& o : in->options)
    if (lower(o.name).rfind(lower(word.substr(0, word.find('='))), 0) == 0) return false;  // an answer to this prompt
  const CommandDef* def = CommandRegistry::instance().find(word);
  if (!def || def->modifiesDocument || (def->group != "Select" && def->name != "SelAll" && def->name != "SelNone")) return false;
  if (!def->inputs.empty() || def->next) {
    say(def->name + " asks a question of its own: use it before or after this command");
    return true;
  }
  const bool picking = in->kind == InputKind::Objects && in->repeat;
  const std::vector<ObjectId> selected = doc_.selectionInOrder(), picks = repeatObjects_;
  std::set<ObjectId> picked;
  for (auto id : picks) picked.insert(refObject(id));
  // It works from what is picked, so that Invert and SelNone mean the picks.
  if (picking) doc_.selectOnly(std::vector<ObjectId>(picked.begin(), picked.end()));
  CommandSession nested(doc_, print_);
  nested.cplane = cplane;
  nested.scripted_ = true;
  const bool ran = nested.start(line) == Status::Done;
  if (!picking) return true;
  const std::vector<ObjectId> now = doc_.selectionInOrder();
  doc_.selectOnly(selected);
  if (!ran) return true;
  const std::set<ObjectId> kept(now.begin(), now.end());
  std::vector<ObjectId> add, drop;
  for (auto id : picks)
    if (!kept.count(refObject(id))) drop.push_back(id), doc_.select(refObject(id), false);
  for (auto id : now)
    if (!picked.count(id)) add.push_back(id);
  if (!drop.empty()) pickObjects(drop, true);
  if (!add.empty())
    for (auto id : pickObjects(add, false))
      if (status_ == Status::Collecting) doc_.select(refObject(id));
  refreshStep();
  return true;
}

// "Copy", "Copy=Yes", "_Copy=_Yes" and the start of an option's name. False: not an option here.
bool CommandSession::optionToken(const std::string& tokIn) {
  auto* in = currentInput();
  if (!in || in->options.empty()) return false;
  std::string tok = bare(tokIn);
  auto eq = tok.find('=');
  std::string name = lower(eq == std::string::npos ? tok : tok.substr(0, eq));
  if (name.empty()) return false;
  const bool wordsAreAnswers = in->kind == InputKind::Text;
  if (eq == std::string::npos && wordsAreAnswers && tok == tokIn) return false;
  std::string found;
  int n = 0;
  if (name.size() == 1) {  // the underlined letter picks its option
    const std::vector<int> letters = optionLetters(in->options);
    for (std::size_t i = 0; i < letters.size(); ++i)
      if (letters[i] >= 0 && char(std::tolower((unsigned char)in->options[i].name[std::size_t(letters[i])])) == name[0]) found = in->options[i].name, n = 1;
  }
  if (!n)
    for (auto& o : in->options) {
      if (lower(o.name) == name) {
        found = o.name, n = 1;
        break;
      }
      if (lower(o.name).rfind(name, 0) == 0) found = o.name, ++n;
    }
  if (n == 0) return false;
  if (in->kind == InputKind::Choice && eq == std::string::npos)  // the choices themselves come first
    for (auto& c : in->choices)
      if (lower(c).rfind(name, 0) == 0) return false;
  if (n > 1) {
    say("More than one option starts with " + tok);
    return true;
  }
  return eq == std::string::npos ? pressOption(found) : setOption(found, tok.substr(eq + 1));
}

Vec3 CommandSession::heldPoint(const Vec3& pIn) const {
  Vec3 p = pIn;
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Point) return p;
  if (in->alongLine) {
    Vec3 d = in->alongLine->second.normalized();
    p = in->alongLine->first + d * (p - in->alongLine->first).dot(d);
  }
  if (!in->onShape.IsNull()) p = geom::closestPoint(in->onShape, p);
  if (in->adjust) p = in->adjust(p);
  return p;
}

std::optional<CommandPreview> CommandSession::preview(const std::optional<Vec3>& cursor) {
  auto* in = currentInput();
  if (!in || !def_ || !def_->preview) return std::nullopt;
  std::optional<InputValue> next;
  if (in->kind == InputKind::Point) {
    if (in->repeat) {
      auto ps = repeatPoints_;
      if (cursor) ps.push_back(*cursor);
      if (!ps.empty()) next = ps;
    } else if (cursor && in->orNumber && in->alongLine &&
               std::abs((*cursor - in->from.value_or(in->alongLine->first)).dot(in->alongLine->second)) < 1e-9) {
      // A height seen from straight above, where the mouse gives none: what Enter would give, or the base alone.
      double d = 0;
      next = parseDouble(usual(*in), d) ? d : 0.01;
    } else if (cursor) {
      next = *cursor;
    } else if (double d; in->orNumber && !in->defaultValue.empty() && parseDouble(usual(*in), d)) {
      next = d;   // a size that can be clicked or typed: with the mouse elsewhere, what Enter would give
    }
  } else if (in->kind == InputKind::Number || in->kind == InputKind::Integer) {
    // What a click there would give, else what Enter gives.
    double d;
    if (const auto v = cursor ? measured(*cursor) : std::nullopt) next = *v;
    else if (parseDouble(usual(*in), d)) next = d;
  }
  // The same question again (the mouse rests, or is elsewhere) has the same answer.
  std::string asked = def_->name + '\n' + std::to_string(values_.size()) + ' ' + std::to_string(doc_.changeCounter()) + ' ' + in->key;
  auto put = [&](const Vec3& p) {
    char b[100];
    std::snprintf(b, sizeof b, " %.17g %.17g %.17g", p.x, p.y, p.z);
    asked += b;
  };
  const Plane& w = workPlane();
  for (const Vec3& p : {w.origin, w.xAxis, w.yAxis, view.eye, view.screen.origin, view.screen.xAxis, view.screen.yAxis}) put(p);
  if (next) {
    if (auto* p = std::get_if<Vec3>(&*next)) put(*p);
    if (auto* d = std::get_if<double>(&*next)) put({*d, 0, 0});
    if (auto* ps = std::get_if<std::vector<Vec3>>(&*next))
      for (auto& p : *ps) put(p);
  }
  for (auto& [k, v] : options_) asked += '\n' + k + '=' + v;
  if (asked != previewFor_) {
    previewKept_ = freshPreview(next);
    previewFor_ = asked, ++previewStamp_;
  }
  return previewKept_;
}

std::optional<CommandPreview> CommandSession::freshPreview(const std::optional<InputValue>& next) const {
  std::vector<std::string> keys = keys_;
  std::vector<InputValue> values = values_;
  if (next) {
    // A fixed list of prompts has a place for each answer already; the one being asked is filled in.
    if (!def_->next && index_ < values.size()) {
      values[index_] = *next;
      for (std::size_t i = index_ + 1; i < values.size() && i < def_->inputs.size(); ++i) {   // the rest as Enter would answer
        const InputSpec& in = def_->inputs[i];
        double d;
        if (!std::holds_alternative<std::monostate>(values[i]) || in.defaultValue.empty()) continue;
        if ((in.kind == InputKind::Number || in.kind == InputKind::Integer) && parseDouble(usual(in), d)) values[i] = d;
        else if (in.kind == InputKind::Choice) values[i] = usual(in);
      }
    }
    else {
      keys.push_back(step_ ? step_->key : ""), values.push_back(*next);
      for (int guard = 0; def_->previewFillsRest && guard < 8; ++guard) {
        const auto s = def_->next(Answers(doc_, workPlane(), keys, values, options_, startCPlane_, view));
        double d;
        if (!s || s->kind != InputKind::Number || !parseDouble(usual(*s), d)) break;
        keys.push_back(s->key), values.push_back(d);
      }
    }
  }
  CommandContext ctx(doc_, workPlane(), std::move(values), {});
  ctx.setFlow(std::move(keys), options_, startCPlane_, view);
  CommandPreview out;
  try {
    def_->preview(ctx, out);
  } catch (const std::exception& e) {
    // Before every answer is in there is nothing to say, except where a size is being given and does not work
    // ("try a smaller radius"): that is shown beside the cursor, as it is when every answer is in.
    const InputSpec* in = currentInput();
    const bool sizing = next && in && (in->kind == InputKind::Number || (in->kind == InputKind::Point && in->orNumber)) && std::string(e.what()).rfind("missing", 0) != 0;
    if (!sizing && (!step_ || !step_->review)) return std::nullopt;
    out = {};
    out.label = e.what();
  } catch (...) {
    return std::nullopt;
  }
  return out;
}

bool CommandSession::lineAnswersAll() const {
  auto* in = currentInput();
  return in && in->review && wantOption_.empty() && wordsUsed_ >= in->words.size();
}

bool CommandSession::wordToken(const std::string& tok) {
  auto* in = currentInput();
  if (!in || !in->review) return false;
  for (std::size_t i = wordsUsed_; i < in->words.size(); ++i)
    for (auto& o : in->options)
      if (o.name == in->words[i])
        if (const std::string v = valueNamed(o, tok, wordsFollow_ || scripted_); !v.empty()) {
          wordsUsed_ = i + 1;
          return setOption(std::string(o.name), v);
        }
  return false;
}

CommandSession::Status CommandSession::feedText(const std::string& text) {
  if (status_ != Status::Collecting) return start(text);
  auto toks = splitArgs(text);
  // A line typed where words are wanted is the words, spaces and all.
  if (auto* in = currentInput(); in && in->kind == InputKind::Text && toks.size() > 1 && wantOption_.empty() &&
                                 text.find('"') == std::string::npos && !namesOption(in->options, toks[0])) {
    store(text);
    return advance();
  }
  if (toks.empty()) return enter();
  // So is a line typed for an option that takes words: X "0 3*6000".
  if (wantsOptionText() && toks.size() > 1 && text.find('"') == std::string::npos) {
    const std::string name = wantOption_;
    wantOption_.clear();
    const auto from = text.find_first_not_of(" \t"), to = text.find_last_not_of(" \t");
    setOption(name, text.substr(from, to - from + 1));
    return advance();
  }
  wordsFollow_ = scripted_;
  feedTokens(toks, 0);
  if (toks.size() > 1 && lineAnswersAll()) return enter();
  return advance();
}

void CommandSession::feedTokens(const std::vector<std::string>& given, std::size_t first) {
  std::vector<std::string> toks = given;
  std::size_t i = first;
  for (; i < toks.size() && status_ == Status::Collecting; ++i) {
    lineGoesOn_ = true;
    skipUnasked();
    if (!currentInput()) {
      bool took = false;
      const auto eq = toks[i].find('=');   // a trailing value may carry its name: DeleteInput=No
      for (auto& o : def_->trailing)
        if (const std::string v = eq == std::string::npos ? valueNamed(o, toks[i], true)
                                  : lower(toks[i].substr(0, eq)) == lower(o.name) ? valueNamed(o, toks[i].substr(eq + 1), true) : std::string();
            !v.empty()) {
          options_[o.name] = v, took = true;
          break;
        }
      if (took) continue;
      const std::string w = lower(toks[i]);
      if (def_->trailingToggle.empty() || (w != "yes" && w != "no")) break;
      options_[def_->trailingToggle] = w == "yes" ? "Yes" : "No";  // "ExtrudeCrv 5 No"
      continue;
    }
    // A word after the Enter that ends a list of points: InterpCrv 0,0 9,0 9,9 Enter Yes.
    if (def_->next && !def_->trailingToggle.empty() && currentInput()->repeat && currentInput()->kind == InputKind::Point &&
        lower(toks[i]) == "enter" && i + 1 < toks.size()) {
      const std::string w = lower(toks[i + 1]);
      double d;
      if (w == "yes" || w == "no" || parseDouble(w, d)) {
        options_[def_->trailingToggle] = w == "yes" ? "Yes" : w == "no" ? "No" : toks[i + 1];
        ++i;
        feedToken("enter");
        continue;
      }
    }
    // The last answer may be several words: AssignMaterial #1 enter White marble.
    if (index_ + 1 == def_->inputs.size() && def_->inputs[index_].kind == InputKind::Text && lower(toks[i]) != "enter" &&
        !(currentInput() && namesOption(currentInput()->options, toks[i]))) {
      std::string rest = toks[i];
      while (++i < toks.size()) rest += " " + toks[i];
      feedToken(rest);
      return;
    }
    // With fixed prompts, an option may stand after the value it goes with: set it before that value runs the command.
    if (auto* in = currentInput(); def_ && !def_->next && !in->options.empty())
      for (std::size_t j = i + 1; j < toks.size();)
        if (toks[j].find('=') != std::string::npos && namesOption(in->options, toks[j])) {
          const std::string option = toks[j];
          toks.erase(toks.begin() + std::ptrdiff_t(j));
          feedToken(option);
        } else {
          ++j;
        }
    refused_ = false;
    // Do not run at the last answer while the line still has the values that may follow it.
    moreTyped_ = !def_->trailing.empty() && i + 1 < toks.size();
    lineGoesOn_ = i + 1 < toks.size();
    feedToken(toks[i]);
    moreTyped_ = lineGoesOn_ = false;
    if (refused_ && !scripted_ && !wordsFollow_) {  // typed at a prompt: the rest of the line meant something else too
      ++i;
      break;
    }
    wordsFollow_ = true;
  }
  lineGoesOn_ = false;
  // Words with nothing left to answer are said so, not dropped in silence.
  if (status_ == Status::Done || status_ == Status::Collecting) {
    std::string extra;
    for (; i < toks.size(); ++i)
      if (const std::string w = lower(toks[i]); w != "enter" && w != "_enter") extra += (extra.empty() ? "" : " ") + toks[i];
    if (!extra.empty()) say("Not understood, so left out: " + extra);
  }
}

CommandSession::Status CommandSession::feedToken(const std::string& typed) {
  spareEnter_ = false;
  // _Enter, _Yes: the underscore only says the word is English.
  const std::string tok = typed.size() > 1 && typed[0] == '_' && std::isalpha(static_cast<unsigned char>(typed[1])) ? typed.substr(1) : typed;
  if (status_ == Status::Collecting) {
    const bool more = std::exchange(lineGoesOn_, true);   // this word may be the answer only a line gives
    skipUnasked();
    lineGoesOn_ = more;
  }
  auto* in = currentInput();
  std::string lt = lower(tok);
  if (!in) {
    if (lt != "enter" && lt != "_enter") say("Not understood, so left out: " + tok);
    return status_;
  }
  if (!wantOption_.empty()) {
    std::string name = wantOption_;
    wantOption_.clear();
    if (lt != "enter" && lt != "_enter") setOption(name, tok);
    return status_;
  }
  if (lt == "enter" || lt == "_enter") return enter();
  if (in->kind == InputKind::Point && pointModToken(tok)) return status_;
  if (lt == "undo" && in->kind == InputKind::Point && in->repeat && !repeatPoints_.empty()) {
    repeatPoints_.pop_back();
    lastPoint_ = repeatPoints_.empty() ? std::optional<Vec3>{} : std::optional<Vec3>{repeatPoints_.back()};
    refreshStep();
    return status_;
  }
  if (wordToken(tok) || optionToken(tok)) return status_;
  in = currentInput();
  if (!in) return status_;
  switch (in->kind) {
    case InputKind::Point: {
      // "Close" among the points closes the curve and ends the command, as in Rhino.
      if (in->repeat && (lt == "close" || lt == "c") && repeatPoints_.size() >= 3 && index_ + 1 < def_->inputs.size())
        if (const InputSpec& next = def_->inputs[index_ + 1];
            next.kind == InputKind::Choice && lower(next.prompt).rfind("close", 0) == 0) {
          enter();
          return feedToken("Yes");
        }
      // #5@x,y,z: the point as a click on that object gives it.
      if (in->onPick && tok[0] == '#') {
        const auto at = tok.find('@');
        const ObjectId id = std::strtoull(tok.c_str() + 1, nullptr, 10);
        const auto p = at == std::string::npos ? std::nullopt : parsePoint(tok.substr(at + 1), cplane, lastPoint_, doc_.state().units);
        const auto o = doc_.get(id);
        if (p && o && in->onPick(*o)) return feedPick(id, *p);
        say("Type an object and a place on it as #5@x,y,z, or a point as x,y,z");
        return status_;
      }
      // One number is an answer where the prompt takes one. (Elsewhere the app holds the cursor at that distance.)
      if (double d; parseLengthText(tok, doc_.state().units, d)) {
        if (!in->numberOption.empty() && !scripted_) {
          setOption(in->numberOption, tok);
          return status_;
        }
        if (in->orNumber) {
          if (refusesNumber(*in, d)) return status_;
          store(d);
          return status_;
        }
      }
      auto p = parsePoint(tok, cplane, lastPoint_ ? lastPoint_ : anchor_, doc_.state().units);
      // Yes or No straight after the points: "Polyline 0,0 9,0 9,9 Yes".
      if (!p && in->repeat && def_->next && def_->trailingToggle == "Closed" && (lt == "yes" || lt == "no") &&
          int(repeatPoints_.size()) >= in->minCount) {
        options_[def_->trailingToggle] = lt == "yes" ? "Yes" : "No";
        return enter();
      }
      if (!p && in->repeat && (int)repeatPoints_.size() >= in->minCount) {
        // The points are finished only when the word answers the next prompt; a slip is not an Enter.
        if (fitsNextPrompt(tok)) {
          enter();
          return feedToken(tok);
        }
        refused_ = true;
        say("Not understood: " + tok + ". Type a point as x,y or x,y,z, or press Enter when done");
        return status_;
      }
      if (!p) {
        say("Type a point as x,y or x,y,z, or click in a viewport");
        return status_;
      }
      return feedPoint(*p);
    }
    case InputKind::Number:
    case InputKind::Integer: {
      double d;
      const bool length = in->kind == InputKind::Number &&
                          (in->measure == InputSpec::Measure::Distance || in->measure == InputSpec::Measure::OffAxis) && !in->asTyped;
      auto plain = [&] {  // a ratio or an angle: a number, or a formula
        if (parseDouble(tok, d)) return true;
        const auto v = calc::angle(tok);
        if (v) d = *v;
        return bool(v);
      };
      if (length ? !parseLengthText(tok, doc_.state().units, d) : !plain()) {
        // Allow a distance to be given as two points "p1 p2"? Keep simple: numbers only.
        say("Type a number");
        return status_;
      }
      if (refusesNumber(*in, d)) return status_;
      refPoint_.reset();
      store(d);
      return status_;
    }
    case InputKind::Text:
      store(tok);
      return status_;
    case InputKind::Choice: {
      for (auto& c : in->choices)
        if (lower(c) == lt) {
          store(c);
          return status_;
        }
      for (auto& c : in->choices)
        if (lower(c).rfind(lt, 0) == 0) {
          store(c);
          return status_;
        }
      say("Choose one of the options");
      return status_;
    }
    case InputKind::Objects: {
      bool objectToken = tok[0] == '#' || lt == "all" || lt == "last" || lt == "selected" || lt == "sel";
      if (double v; !in->numberOption.empty() && repeatObjects_.empty() && tok[0] != '#' && parseLengthText(tok, doc_.state().units, v)) {
        if (v <= 0) say(in->numberOption + " must be more than zero");
        else {
          // One option, or several that take the same figure (Chamfer's two distances).
          const std::string names = in->numberOption;
          const bool edges = in->repeat;
          const std::size_t comma = names.find(',');
          setOption(names.substr(0, comma), plainNumber(v));
          if (comma != std::string::npos) setOption(names.substr(comma + 1), plainNumber(v));
          say((comma == std::string::npos ? names + " is " : std::string("Both distances are ")) + tok + (edges ? ". Now pick the edges, then Enter." : ". Now pick the curves."));
        }
        return status_;
      }
      if (!objectToken && (int)repeatObjects_.size() >= std::max(1, in->minCount)) {
        // The object list is finished when this token answers the next input; a slip is not an Enter.
        if (fitsNextPrompt(tok)) {
          enter();
          return feedToken(tok);
        }
        refused_ = true;
        say("Not understood: " + tok + ". Select more objects, or press Enter when done");
        return status_;
      }
      std::vector<ObjectId> ids;
      if (lt == "all") {
        for (auto id : doc_.objectIds())
          if (auto o = doc_.get(id); o && (in->anyState || doc_.isSelectable(*o)) && (!in->filter || in->filter(*o)))
            ids.push_back(id);
      } else if (lt == "last") {
        // What the last command made (all of it, like Rhino), else the newest object.
        for (auto id : doc_.lastCreated())
          if (auto o = doc_.get(id); o && (!in->filter || in->filter(*o))) ids.push_back(id);
        if (ids.empty()) {
          auto all = doc_.objectIds();
          if (!all.empty()) ids.push_back(all.back());
        }
      } else if (lt == "selected" || lt == "sel") {
        ids = doc_.selectionInOrder();
      } else {
        std::string t = tok[0] == '#' ? tok.substr(1) : tok;
        double d;
        std::optional<Vec3> where;
        if (auto at = t.find('@'); at != std::string::npos) {
          where = parsePoint(t.substr(at + 1), cplane, lastPoint_, doc_.state().units);
          t = t.substr(0, at);
        }
        auto dotE = lower(t).find(".e");
        auto dotF = lower(t).find(".f");
        auto dotV = lower(t).find(".v");
        if (dotV != std::string::npos) {  // #5.v7: vertex 7 of mesh 5
          double v;
          if (parseDouble(t.substr(0, dotV), d) && parseDouble(t.substr(dotV + 2), v) && doc_.get(ObjectId(d)) && v >= 1) {
            ids.push_back(vertexRef(ObjectId(d), int(v)));
          } else {
            say("Type a mesh vertex as #object.vN, for example #5.v7");
            return status_;
          }
        } else if (dotF != std::string::npos) {  // #5.f2: face 2 of object 5
          double f;
          if (parseDouble(t.substr(0, dotF), d) && parseDouble(t.substr(dotF + 2), f) && doc_.get(ObjectId(d)) && f >= 1)
            ids.push_back(faceRef(ObjectId(d), int(f)));
          else {
            say("Type a face as #object.fN, for example #5.f2");
            return status_;
          }
        } else if (dotE != std::string::npos) {  // #5.e3: edge 3 of object 5
          double e;
          if (parseDouble(t.substr(0, dotE), d) && parseDouble(t.substr(dotE + 2), e) && doc_.get(ObjectId(d)) && e >= 1)
            ids.push_back(edgeRef(ObjectId(d), int(e)));
          else {
            say("Type an edge as #object.eN, for example #5.e3");
            return status_;
          }
        } else if (parseDouble(t, d) && doc_.get(ObjectId(d))) ids.push_back(ObjectId(d));
        else {
          say("Select objects in a viewport, or type all, last or an object number like #3");
          return status_;
        }
        if (where && !ids.empty()) pickedAt(ids.back(), *where);
      }
      return feedObjects(ids);
    }
  }
  return status_;
}

std::optional<InputSpec> CommandSession::promptAfterList() const {
  auto* in = currentInput();
  if (!in) return std::nullopt;
  const InputValue list = in->kind == InputKind::Point ? InputValue(repeatPoints_) : InputValue(repeatObjects_);
  std::vector<InputValue> values = values_;
  if (!def_->next) {
    values[index_] = list;
    for (std::size_t i = index_ + 1; i < def_->inputs.size(); ++i)
      if (const InputSpec& n = def_->inputs[i]; !n.when || n.when(values)) return n;
    return std::nullopt;
  }
  std::vector<std::string> keys = keys_;
  keys.push_back(in->key);
  values.push_back(list);
  OptionValues options = options_;
  for (int guard = 0; guard < 8; ++guard) {
    std::optional<InputSpec> n;
    try {
      n = def_->next(Answers(doc_, workPlane(), keys, values, options, startCPlane_, view));
    } catch (const std::exception&) {
      return std::nullopt;
    }
    if (!n) return n;
    bool fresh = false;
    for (auto& o : n->options) fresh |= options.emplace(o.name, o.value).second;
    if (!fresh) return n;  // else the prompt may depend on them
  }
  return std::nullopt;
}

bool CommandSession::fitsNextPrompt(const std::string& tok) const {
  const auto n = promptAfterList();
  if (!n) return false;
  const std::string lt = lower(tok);
  const LengthUnit units = doc_.state().units;
  double d;
  if (n->kind != InputKind::Text && namesOption(n->options, tok)) return true;
  switch (n->kind) {
    case InputKind::Point:
      if ((n->orNumber || !n->numberOption.empty()) && parseLengthText(tok, units, d)) return true;
      return parsePoint(tok, cplane, lastPoint_ ? lastPoint_ : anchor_, units).has_value();
    case InputKind::Number:
    case InputKind::Integer:
      return n->kind == InputKind::Number && (n->measure == InputSpec::Measure::Distance || n->measure == InputSpec::Measure::OffAxis) && !n->asTyped ? parseLengthText(tok, units, d) : parseDouble(tok, d);
    case InputKind::Text:
      return wordsFollow_ || scripted_;  // any word would do, so one typed alone waits for Enter
    case InputKind::Choice:
      for (auto& c : n->choices)
        if (lower(c).rfind(lt, 0) == 0) return true;
      for (auto& w : n->words)
        for (auto& o : n->options)
          if (o.name == w && !valueNamed(o, tok, true).empty()) return true;
      return false;
    case InputKind::Objects:
      if (!n->numberOption.empty() && parseLengthText(tok, units, d)) return true;
      return parseDouble(tok, d) && d >= 1 && doc_.get(ObjectId(d));
  }
  return false;
}

CommandSession::Status CommandSession::feedPoint(const Vec3& pIn) {
  auto* in = currentInput();
  if (!in) return status_;
  if (!wantOption_.empty()) {
    // A click while an option's number is wanted: the distance from the last point.
    if (lastPoint_) setOption(std::string(wantOption_), std::to_string((pIn - *lastPoint_).length()));
    return status_;
  }
  if (in->kind == InputKind::Point && !heldCPlane_ && keepsFirstPlane(*def_)) heldCPlane_ = cplane;
  Vec3 given = pIn;
  if (in->kind == InputKind::Point) {
    given = pointModHeld(pIn);
    if (takePointModPoint(given) || !takeFilterPoint(given)) return status_;
  }
  const Vec3 p = in->kind == InputKind::Point ? heldPoint(given) : given;
  if (in->kind != InputKind::Point) {
    // A click while a number is wanted: the distance from the prompt's own place or the last point, or for an angle
    // or a ratio, two clicks measured about it.
    if (in->kind == InputKind::Number && takesClick()) {
      if (in->alongFace < 0 && (in->measure == InputSpec::Measure::Angle || in->measure == InputSpec::Measure::Ratio) && !refPoint_) {
        if ((p - in->from.value_or(*lastPoint_)).length() > 1e-9) refPoint_ = p;
        return status_;
      }
      auto v = measured(p);
      if (!v || refusesNumber(*in, *v)) return status_;
      refPoint_.reset();
      // A fixed list of prompts goes on measuring from its last point (the centre), not from this click.
      if (in->measure == InputSpec::Measure::Distance && def_->next) lastPoint_ = p;
      store(*v);
      return advance();
    }
    return status_;
  }
  lastPoint_ = p;
  // The object it was clicked on, or none for a point typed in the place of one taken back.
  const std::string on = pointKey(answered(), in->repeat ? repeatPoints_.size() : 0);
  if (pointOn_ != kNoObject) options_[on] = std::to_string(pointOn_);
  else options_.erase(on);
  endPointHelps();
  if (in->repeat) {
    repeatPoints_.push_back(p);
    refreshStep();
    if (in = currentInput(); in && in->maxCount > 0 && int(repeatPoints_.size()) >= in->maxCount) return enter();
    return advance();  // a point can finish the list (a curve closing on its start)
  }
  store(p);
  return advance();
}

CommandSession::Status CommandSession::feedPick(ObjectId id, const Vec3& p) {
  pointOn_ = refObject(id);
  const Status s = feedPoint(p);
  pointOn_ = kNoObject;
  return s;
}

std::vector<ObjectId> CommandSession::pickObjects(const std::vector<ObjectId>& given, bool off) {
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Objects) return {};
  const bool parts = std::any_of(given.begin(), given.end(), isSubRef);
  const std::vector<ObjectId> ids = in->repeat && !parts ? doc_.withGroups(given) : given;
  std::vector<ObjectId> done;
  auto listed = [](const std::vector<ObjectId>& l, ObjectId id) { return std::find(l.begin(), l.end(), id) != l.end(); };
  if (off) {
    std::erase_if(repeatObjects_, [&](ObjectId id) {
      if (!listed(ids, id)) return false;
      done.push_back(id);
      return true;
    });
    return done;
  }
  const std::vector<ObjectId> before = repeatObjects_;
  const std::size_t slot = answered();
  feedObjects(ids);
  std::vector<ObjectId> now = repeatObjects_;  // or it was the answer already
  if (answered() != slot || status_ != Status::Collecting)
    if (slot < values_.size())
      if (auto* v = std::get_if<std::vector<ObjectId>>(&values_[slot])) now = *v;
  for (auto id : ids)
    if (listed(now, id) && !listed(before, id)) done.push_back(id);
  return done;
}

std::optional<std::pair<Vec3, Vec3>> CommandSession::faceLine() const {
  auto* in = currentInput();
  if (!in || in->alongFace < 0 || std::size_t(in->alongFace) >= values_.size()) return std::nullopt;
  const auto* ids = std::get_if<std::vector<ObjectId>>(&values_[std::size_t(in->alongFace)]);
  if (!ids || ids->empty()) return std::nullopt;
  try {
    TopExp_Explorer x(shapeOfRef(doc_, ids->front()), TopAbs_FACE);
    if (!x.More()) return std::nullopt;
    const TopoDS_Face f = TopoDS::Face(x.Current());
    TopLoc_Location where;
    if (BRep_Tool::Surface(f, where).IsNull()) return std::nullopt;   // a mesh: no surface to measure along
    double u0, u1, v0, v1;
    BRepTools::UVBounds(f, u0, u1, v0, v1);
    BRepGProp_Face at(f);
    gp_Pnt p;
    gp_Vec n;
    at.Normal((u0 + u1) / 2, (v0 + v1) / 2, p, n);
    if (n.Magnitude() < 1e-12) return std::nullopt;
    n.Normalize();
    return std::pair<Vec3, Vec3>{{p.X(), p.Y(), p.Z()}, {n.X(), n.Y(), n.Z()}};
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

bool CommandSession::takesClick() const {
  auto* in = currentInput();
  if (!in) return false;
  return in->kind == InputKind::Point || (in->kind == InputKind::Number && !in->typedOnly && (lastPoint_ || faceLine()));
}

std::optional<double> CommandSession::measured(const Vec3& p) const {
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Number || in->typedOnly) return std::nullopt;
  if (const auto line = faceLine()) return (p - line->first).dot(line->second);
  if (!lastPoint_) return std::nullopt;
  if (in->measure == InputSpec::Measure::Distance) return (p - in->from.value_or(*lastPoint_)).length() * in->clickScale;
  if (in->measure == InputSpec::Measure::OffAxis) {
    std::vector<Vec3> at;
    for (std::size_t i = 0; i < index_ && i < values_.size(); ++i)
      if (auto* v = std::get_if<Vec3>(&values_[i])) at.push_back(*v);
    if (at.size() < 2) return (p - *lastPoint_).length();
    const Vec3 a = at[at.size() - 2], along = (at.back() - a).normalized(), out = p - a;
    return (out - along * out.dot(along)).length();
  }
  const Vec3 centre = in->from.value_or(*lastPoint_);
  Vec3 d = p - centre;
  if (!refPoint_) return std::nullopt;
  Vec3 r = *refPoint_ - centre;
  if (in->measure == InputSpec::Measure::Ratio) {
    double v = d.length() / r.length();
    return v > 1e-9 ? std::optional<double>(v) : std::nullopt;
  }
  auto dir = [&](const Vec3& v) { return std::atan2(v.dot(cplane.yAxis), v.dot(cplane.xAxis)); };
  double a = (dir(d) - dir(r)) * 180.0 / 3.14159265358979323846;
  while (a > 180) a -= 360;
  while (a <= -180) a += 360;
  return a;
}

std::vector<ObjectId> CommandSession::objectsGiven(int i) const {
  if (i < 0 || std::size_t(i) >= values_.size() || std::size_t(i) >= index_) return {};
  if (auto v = std::get_if<std::vector<ObjectId>>(&values_[i])) return *v;
  return {};
}

CommandSession::Status CommandSession::feedObjects(const std::vector<ObjectId>& ids) {
  spareEnter_ = false;
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Objects) return status_;
  int hiddenOrLocked = 0;
  std::set<ObjectId> seen;
  std::string partHint;
  for (auto id : ids) {
    auto o = doc_.get(refObject(id));
    if (!o) continue;
    if (!in->anyState && !doc_.isSelectable(*o)) {
      ++hiddenOrLocked;
      continue;
    }
    if (isSubRef(id) && in->takesParts) {
      if (std::find(repeatObjects_.begin(), repeatObjects_.end(), id) == repeatObjects_.end()) repeatObjects_.push_back(id);
      continue;
    }
    if (isSubRef(id)) {
      using Part = InputSpec::MeshPart;
      if (o->kind() == GeomKind::Mesh && in->meshPart != Part::None) {
        const Part p = isFaceRef(id) ? Part::Face : isVertexRef(id) ? Part::Vertex : Part::Edge;
        const auto t = mesh::topologyOf(o->shape);
        const int n = p == Part::Face ? int(t->sides.size()) : p == Part::Vertex ? t->count() : int(t->edges.size());
        if (p != in->meshPart || refEdge(id) > n) continue;
        if (seen.empty()) seen.insert(repeatObjects_.begin(), repeatObjects_.end());
        if (seen.insert(id).second) repeatObjects_.push_back(id);
        continue;
      }
      if (isVertexRef(id) || (isFaceRef(id) ? !in->acceptFaces : !in->acceptEdges)) continue;
      Object edge;
      try {
        edge.shape = shapeOfRef(doc_, id);
      } catch (const std::exception&) {
        continue;
      }
      if (in->filter && !in->filter(edge)) continue;
    } else if ((in->filter && !in->filter(*o)) || (in->meshPart != InputSpec::MeshPart::None && !in->orWhole)) {
      if (in->meshPart != InputSpec::MeshPart::None && o->kind() == GeomKind::Mesh && !in->window)
        partHint = in->meshPart == InputSpec::MeshPart::Face ? "f" : in->meshPart == InputSpec::MeshPart::Edge ? "e" : "v";
      continue;
    }
    if (std::find(repeatObjects_.begin(), repeatObjects_.end(), id) == repeatObjects_.end()) repeatObjects_.push_back(id);
  }
  if (!partHint.empty() && repeatObjects_.empty())
    say(std::string("Click the ") + (partHint == "f" ? "faces" : partHint == "e" ? "edges" : "vertices") + " of the mesh, or type them as #object." + partHint + "N");
  if (hiddenOrLocked && repeatObjects_.empty())
    say(hiddenOrLocked == 1 ? "That object is hidden or locked (Show, Unlock)" : "Those objects are hidden or locked (Show, Unlock)");
  if (!in->repeat && (int)repeatObjects_.size() >= in->minCount) {
    const bool spare = in->enterAfter && !scripted_ && !replaying_;  // read before the answer replaces `in`
    store(std::vector<ObjectId>(repeatObjects_));
    repeatObjects_.clear();
    advance();
    spareEnter_ = spare;
    return status_;
  }
  return status_;
}

CommandSession::Status CommandSession::enter() {
  auto* in = currentInput();
  if (!in) return status_;
  if (std::exchange(spareEnter_, false) && repeatObjects_.empty()) return status_;
  if (!wantOption_.empty()) {  // Enter keeps the option as it was
    wantOption_.clear();
    return status_;
  }
  // Enter with nothing given yet ends the command, as in Rhino: a right click that repeats one too many is undone by the next.
  const bool nothing = !finishing_ && !scripted_ && !replaying_ && in->minCount > 0 && in->defaultValue.empty() && repeatPoints_.empty() && repeatObjects_.empty() &&
                       (answered() == 0 || in->kind == InputKind::Objects);
  if (nothing) {
    if (in->kind == InputKind::Objects) say("Nothing picked");
    status_ = Status::Cancelled;
    step_.reset();
    mod_ = {}, filterNext_ = filterHave_ = 0;
    return status_;
  }
  if (in->repeat && in->kind == InputKind::Point) {
    if ((int)repeatPoints_.size() < in->minCount) {
      say("Need at least " + std::to_string(in->minCount) + " points");
      return status_;
    }
    store(std::vector<Vec3>(repeatPoints_));
    repeatPoints_.clear();
    return advance();
  }
  if (in->kind == InputKind::Objects) {
    if ((int)repeatObjects_.size() < in->minCount) {
      if (in->minCount == 0) {
        store(std::vector<ObjectId>{});
        return advance();
      }
      say("Select at least " + std::to_string(in->minCount) + " object" + (in->minCount == 1 ? "" : "s"));
      return status_;
    }
    store(std::vector<ObjectId>(repeatObjects_));
    repeatObjects_.clear();
    return advance();
  }
  if (!in->defaultValue.empty()) {
    std::string d = usual(*in);
    feedToken(d);
    return advance();
  }
  if (in->minCount == 0) {
    store(std::monostate{});
    return advance();
  }
  say(in->prompt + " is needed");
  return status_;
}

CommandSession::Status CommandSession::cancel() {
  // Segments drawn one by one are there already for the person drawing them: Esc ends, not erases.
  if (status_ == Status::Collecting && def_ && def_->keepsOnCancel)
    if (auto* in = currentInput(); in && in->repeat && in->kind == InputKind::Point && int(repeatPoints_.size()) >= in->minCount) {
      wantOption_.clear();
      return enter();
    }
  if (status_ == Status::Collecting) say("Cancelled");
  status_ = Status::Cancelled;
  repeatPoints_.clear();
  repeatObjects_.clear();
  step_.reset();
  wantOption_.clear();
  mod_ = {}, filterNext_ = filterHave_ = 0;
  return status_;
}

// The views need triangles of every new surface. Made here, they do not stall the window
// after the command, and Esc still takes the whole step back.
void CommandSession::meshNewShapes() {
  for (ObjectId id : doc_.changedInTransaction()) {
    work::check();
    auto o = doc_.get(id);
    if (!o || o->block) continue;
    try {
      const auto note = doc_.state().notes.find("displayquality");
      const std::string file = note == doc_.state().notes.end() ? std::string() : note->second;
      meshForDisplay(o->shape, displayQuality(o->displayQuality.empty() ? file : o->displayQuality));
    } catch (const work::Cancelled&) {
      throw;
    } catch (...) {  // a shape the mesher chokes on is for the view to deal with, not a failed command
    }
  }
}

CommandSession::Status CommandSession::execute() {
  if (beforeRun && !replaying_) {
    std::vector<std::pair<std::string, std::string>> words;
    for (std::size_t i = 0; i < values_.size(); ++i)
      if (const auto* t = std::get_if<std::string>(&values_[i]))
        words.push_back({def_->next ? (i < keys_.size() ? keys_[i] : std::string())
                                    : i < def_->inputs.size() ? def_->inputs[i].prompt + " " + def_->inputs[i].key : std::string(),
                         *t});
    for (const auto& [name, value] : options_)
      if (!name.empty() && name[0] != '\x01') words.push_back({name, value});
    beforeRun(*def_, words);
  }
  CommandContext ctx(doc_, workPlane(), values_, print_);
  if (def_->next) ctx.setFlow(keys_, options_, startCPlane_, view);
  else ctx.setPicks(options_), ctx.setView(view);
  const bool modifies = def_->modifiesDocument;
  // What does not change the model has nothing to put back, and may be writing a file.
  const work::Stop stop = modifies ? work::Stop::Allowed : work::Stop::No;
  const std::uint64_t mark = doc_.revisionMark();
  const work::ByHand hand(byHand && !scripted_ && !keepResult_ && !replaying_);
  try {
    if (modifies) doc_.begin(def_->name);
    // In the window this runs beside the interface, which waits and watches for Esc.
    work::run(def_->name, [&] {
    def_->run(ctx);
    work::check();
    // CreaseSplitting: surfaces with a fold inside come apart there.
    if (modifies)
      if (auto it = doc_.state().notes.find("crease.splitting"); it != doc_.state().notes.end() && it->second == "Yes")
        for (auto id : ctx.created)
          if (auto o = doc_.get(id); o && !o->subd && (o->kind() == GeomKind::Surface || o->kind() == GeomKind::PolySurface || o->kind() == GeomKind::Solid)) {
            Object q = *o;
            if (splitAtFolds(q.shape.edit())) q.names = nameFresh(q.shape, nextTag("fold")), doc_.replace(id, q);
          }
    if (modifies && !replaying_) {
      auto record = values_;
      if (def_->next) {
        auto o = options_;
        o["\x01start"] = planeText(startCPlane_);
        record.push_back(packFlow(keys_, o));
      } else if (!options_.empty()) {
        record.push_back(packFlow({}, options_));  // where things were clicked
      }
      history::afterCommand(doc_, *def_, record, workPlane(), ctx.created, print_);
    }
    if (modifies && work::interactive()) meshNewShapes();
    }, stop);
    if (modifies) doc_.commit();
    created_ = ctx.created, parts_ = ctx.parts;
    if (!created_.empty()) doc_.setLastCreated(created_);
    if (modifies) doc_.noteChanged(mark);
    if (ctx.cplaneChanged) {
      cplaneChanged_ = true;
      newCPlane_ = ctx.newCPlane;
      if (ctx.newCPlane) cplane = *ctx.newCPlane;
    }
    cplaneEverywhere_ = ctx.cplaneEverywhere, cplaneStep_ = ctx.cplaneStep;
    gumball_ = ctx.gumball;
    // Typed or clicked, what a command makes is not selected, as in Rhino: the next command asks for
    // its objects. Scripts and the app's own tools go on with what was made.
    if (!created_.empty()) {
      if (scripted_ || keepResult_ || replaying_) doc_.selectOnly(created_);
      else {
        // What was selected before the command stays so (Move, then Rotate); what was picked for it does not.
        std::vector<ObjectId> keep;
        if (def_->group != "Solid tools")   // those join, cut and round: what comes out is a new thing
          for (auto id : preselected_)
            if (doc_.get(refObject(id))) keep.push_back(refObject(id));
        if (keep.empty()) doc_.clearSelection();
        else doc_.selectOnly(keep);
      }
    }
    if (!ctx.resultMessage.empty()) say(ctx.resultMessage);
    status_ = Status::Done;
    if (def_->next && !scripted_ && !replaying_)
      for (auto& [k, v] : options_)
        if (k[0] != '\x01') rememberedOptions()[def_->name][k] = v;
  } catch (const work::Cancelled&) {
    if (modifies) doc_.rollback();
    say(def_->name + (modifies ? " cancelled: the model is as it was before" : " cancelled"));
    status_ = Status::Cancelled;
    if (replaying_) throw;  // a history remake inside another command: that one is rolled back too
  } catch (const std::exception& e) {
    if (modifies) doc_.rollback();
    say(def_->name + ": " + e.what());
    status_ = Status::Failed;
    // A shape that could not be made from its last point keeps the picks before it.
    if (dynamic_cast<const GeometryError*>(&e) && !scripted_ && !replaying_ && askLastAgain()) status_ = Status::Collecting;
  } catch (...) {
    if (modifies) doc_.rollback();
    say(def_->name + ": the geometry kernel reported an error");
    status_ = Status::Failed;
  }
  return status_;
}

bool CommandSession::askLastAgain() {
  const std::size_t n = def_->next ? values_.size() : index_;
  if (n == 0 || n > values_.size() || !std::holds_alternative<Vec3>(values_[n - 1])) return false;
  std::optional<Vec3> before;
  for (std::size_t i = 0; i + 1 < n; ++i)
    if (auto* p = std::get_if<Vec3>(&values_[i])) before = *p;
  if (!before) return false;  // one point is no work to lose
  ++stamp_;
  if (def_->next) {
    keys_.pop_back(), values_.pop_back(), step_.reset();
    status_ = Status::Collecting;
    refreshStep();
  } else {
    values_[--index_] = std::monostate{};
  }
  lastPoint_ = before;
  return currentInput() != nullptr;
}

std::vector<ObjectId> CommandSession::replay(Document& doc, const CommandDef& def, std::vector<InputValue> values,
                                             const Plane& cplane, std::function<void(const std::string&)> print) {
  std::string err;
  CommandSession s(doc, [&](const std::string& m) {
    err = m;
    if (print) print(m);
  });
  s.cplane = cplane;
  s.def_ = &def;
  s.lastName_ = def.name;
  s.values_ = std::move(values);
  if (def.next) {
    if (!unpackFlow(s.values_, s.keys_, s.options_)) throw GeometryError(def.name + " was recorded by an older version");
    s.startCPlane_ = cplane;
    if (auto it = s.options_.find("\x01start"); it != s.options_.end()) {
      s.startCPlane_ = planeFrom(it->second);
      s.options_.erase(it);
    }
  } else {
    if (s.values_.size() > def.inputs.size()) unpackFlow(s.values_, s.keys_, s.options_);
    s.values_.resize(def.inputs.size());
  }
  s.index_ = def.inputs.size();
  s.replaying_ = true;
  s.status_ = Status::Collecting;
  if (s.execute() != Status::Done) throw GeometryError(err.empty() ? def.name + " could not run again" : err);
  return s.lastCreated();
}

std::vector<ObjectId> CommandSession::runLine(Document& doc, const std::string& line, const Plane& cplane,
                                              std::function<void(const std::string&)> print) {
  std::string err;
  CommandSession s(doc, [&](const std::string& m) {
    err = m;
    if (print) print(m);
  });
  s.cplane = cplane;
  s.scripted_ = true;
  auto st = s.start(line);
  if (st == Status::Collecting) st = s.finishWithDefaults();
  if (st == Status::Collecting) throw GeometryError("\"" + line + "\" is missing: " + s.prompt());
  if (st != Status::Done) throw GeometryError(err.empty() ? "command failed: " + line : err);
  return s.lastCreated();
}

CommandSession::Status CommandSession::finishWithDefaults() {
  // Inputs left over that have defaults or are repeating get finished with Enter.
  int guard = 0;
  while (status_ == Status::Collecting && guard++ < 64) {
    auto* in = currentInput();
    if (!in) break;
    // A value that follows another (a height as the width) is taken only when Enter is really given.
    bool canEnter = (!in->defaultValue.empty() && !in->fixedDefault) || in->repeat || in->minCount == 0 ||
                    (in->kind == InputKind::Objects && !repeatObjects_.empty());
    if (!canEnter) break;
    // Enter that doesn't move on (too few objects picked) would only repeat the same complaint: stop.
    std::string before = prompt();
    std::size_t answered = def_->next ? values_.size() : index_;
    finishing_ = true;
    enter();
    finishing_ = false;
    if (status_ == Status::Collecting && (def_->next ? values_.size() : index_) == answered && prompt() == before) break;
  }
  return status_;
}

}  // namespace ak
