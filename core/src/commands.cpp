#include <akriti/commands.hpp>
#include <akriti/history.hpp>

#include <TopExp.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <akriti/geometry.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <sstream>

namespace ak {

namespace {

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
  return s;
}

bool parseDouble(const std::string& s, double& out) {
  if (s.empty()) return false;
  char* end = nullptr;
  out = std::strtod(s.c_str(), &end);
  return end && *end == '\0';
}

}  // namespace

const char* personaName(Persona p) {
  switch (p) {
    case Persona::Draft: return "Draft";
    case Persona::Model: return "Model";
    case Persona::Bim: return "BIM";
    default: return "All";
  }
}

std::vector<std::string> splitArgs(const std::string& line) {
  std::vector<std::string> out;
  std::string cur;
  bool quoted = false;
  for (char c : line) {
    if (c == '"') {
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

std::optional<Vec3> parsePoint(const std::string& textIn, const Plane& cplaneIn, const std::optional<Vec3>& last) {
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
  // Polar: dist<angle or dist<angle,z (angle in degrees on the cplane, from its x axis)
  auto lt = t.find('<');
  if (lt != std::string::npos) {
    double d, a, z = 0;
    std::string ang = t.substr(lt + 1);
    if (auto cm = ang.find(','); cm != std::string::npos) {
      if (!parseDouble(ang.substr(cm + 1), z)) return std::nullopt;
      ang = ang.substr(0, cm);
    }
    if (!parseDouble(t.substr(0, lt), d) || !parseDouble(ang, a)) return std::nullopt;
    double r = a * 3.14159265358979323846 / 180.0;
    return base + cp.xAxis * (d * std::cos(r)) + cp.yAxis * (d * std::sin(r)) + cp.normal() * z;
  }
  std::vector<double> v;
  std::stringstream ss(t);
  std::string part;
  while (std::getline(ss, part, ',')) {
    double d;
    if (!parseDouble(part, d)) return std::nullopt;
    v.push_back(d);
  }
  if (v.size() < 2 || v.size() > 3) return std::nullopt;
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

TopoDS_Shape shapeOfRef(const Document& doc, ObjectId id) {
  auto o = doc.get(refObject(id));
  if (!o) throw GeometryError("object " + std::to_string(refObject(id)) + " is gone");
  if (!isSubRef(id)) return o->shape;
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

CommandSession::CommandSession(Document& doc, std::function<void(const std::string&)> print)
    : doc_(doc), print_(std::move(print)) {}

const InputSpec* CommandSession::currentInput() const {
  if (status_ != Status::Collecting || !def_ || index_ >= def_->inputs.size()) return nullptr;
  if (def_->inputs[index_].option) return nullptr;  // options come last: nothing more to ask
  return &def_->inputs[index_];
}

std::vector<std::pair<const InputSpec*, std::string>> CommandSession::options() const {
  std::vector<std::pair<const InputSpec*, std::string>> r;
  if (status_ == Status::Collecting && def_)
    for (std::size_t i = 0; i < def_->inputs.size(); ++i)
      if (def_->inputs[i].option) r.push_back({&def_->inputs[i], std::get<std::string>(values_[i])});
  return r;
}

bool CommandSession::setOption(const std::string& typed) {
  if (status_ != Status::Collecting || !def_) return false;
  const auto eq = typed.find('=');
  const std::string name = lower(typed.substr(0, eq)), value = eq == std::string::npos ? "" : lower(typed.substr(eq + 1));
  for (std::size_t i = 0; i < def_->inputs.size(); ++i) {
    const InputSpec& in = def_->inputs[i];
    if (!in.option || lower(in.prompt) != name) continue;
    std::string& now = std::get<std::string>(values_[i]);
    if (in.kind != InputKind::Choice) {
      if (value.empty()) say("Type " + in.prompt + "=value");
      else now = typed.substr(eq + 1);
      return true;
    }
    if (eq == std::string::npos) {
      auto at = std::find(in.choices.begin(), in.choices.end(), now);
      now = at == in.choices.end() || at + 1 == in.choices.end() ? in.choices.front() : *(at + 1);
      return true;
    }
    for (auto& c : in.choices)
      if (!value.empty() && lower(c).rfind(value, 0) == 0) {
        now = c;
        return true;
      }
    std::string all;
    for (auto& c : in.choices) all += (all.empty() ? "" : ", ") + c;
    say(in.prompt + " is one of " + all);
    return true;
  }
  return false;
}

std::string CommandSession::prompt(bool withOptions) const {
  auto* in = currentInput();
  if (!in) return "Command";
  std::string p = in->prompt;
  if (in->kind == InputKind::Choice && !in->choices.empty()) {
    p += " (";
    for (std::size_t i = 0; i < in->choices.size(); ++i) p += (i ? "/" : "") + in->choices[i];
    p += ")";
  }
  if (in->kind == InputKind::Number && in->measure != InputSpec::Measure::Distance && lastPoint_)
    p += refPoint_ ? ", or click the second reference point" : ", or click the first reference point";
  if (in->repeat) p += in->kind == InputKind::Objects ? ". Enter when done" : ". Enter when done";
  if (!in->defaultValue.empty()) p += " <" + in->defaultValue + ">";
  if (auto opts = options(); withOptions && !opts.empty()) {
    p += " (";
    for (std::size_t i = 0; i < opts.size(); ++i) p += (i ? "  " : "") + opts[i].first->prompt + "=" + opts[i].second;
    p += ")";
  }
  return p;
}

CommandSession::Status CommandSession::start(const std::string& line) {
  auto args = splitArgs(line);
  if (args.empty()) {
    // Enter on an empty line repeats the last command, like Rhino.
    if (lastName_.empty()) return status_;
    args.push_back(lastName_);
  }
  const CommandDef* def = CommandRegistry::instance().find(args[0]);
  if (!def) {
    say("Unknown command: " + args[0]);
    status_ = Status::Failed;
    return status_;
  }
  def_ = def;
  lastName_ = def->name;
  values_.assign(def->inputs.size(), std::monostate{});
  for (std::size_t i = 0; i < def->inputs.size(); ++i)
    if (def->inputs[i].option) values_[i] = def->inputs[i].defaultValue;
  index_ = 0;
  repeatPoints_.clear();
  repeatObjects_.clear();
  created_.clear();
  // A new command starts free: no rubber band or ortho lock from the last command's
  // point. Typed relative input (r5,0 or @5,0) may still start from it.
  if (lastPoint_) anchor_ = lastPoint_;
  lastPoint_.reset();
  refPoint_.reset();
  status_ = Status::Collecting;
  // Options on the line are read first: the command may run as soon as the rest is in.
  std::erase_if(args, [&](const std::string& a) { return a.find('=') != std::string::npos && setOption(a); });
  // Objects selected before the command count as the first object input, unless the
  // line itself names objects (scripts: "BooleanDifference #1 enter #2").
  auto looksLikeObjects = [](const std::string& t) {
    std::string l = lower(t);
    return (!t.empty() && t[0] == '#') || l == "all" || l == "last" || l == "sel" || l == "selected";
  };
  bool namesObjects = args.size() > 1 && looksLikeObjects(args[1]);
  if (!namesObjects && !def->inputs.empty() && def->inputs[0].kind == InputKind::Objects && !doc_.selection().empty()) {
    std::vector<ObjectId> sel(doc_.selection().begin(), doc_.selection().end());
    if (def->inputs[0].filter) {
      std::vector<ObjectId> keep;
      for (auto id : sel)
        if (auto o = doc_.get(id); o && def->inputs[0].filter(*o)) keep.push_back(id);
      sel = keep;
    }
    if ((int)sel.size() >= def->inputs[0].minCount) {
      values_[0] = sel;
      index_ = 1;
    }
  }
  for (std::size_t i = 1; i < args.size() && status_ == Status::Collecting; ++i) feedToken(args[i]);
  if (status_ == Status::Collecting) return advance();
  return status_;
}

CommandSession::Status CommandSession::advance() {
  if (status_ != Status::Collecting) return status_;
  if (!def_ || !currentInput()) return execute();
  return status_;
}

CommandSession::Status CommandSession::feedText(const std::string& text) {
  if (status_ != Status::Collecting) return start(text);
  auto toks = splitArgs(text);
  if (toks.empty()) return enter();
  std::erase_if(toks, [&](const std::string& t) { return t.find('=') != std::string::npos && setOption(t); });
  if (toks.empty()) return status_;
  for (auto& t : toks) {
    if (status_ != Status::Collecting) break;
    feedToken(t);
  }
  return advance();
}

CommandSession::Status CommandSession::feedToken(const std::string& tok) {
  auto* in = currentInput();
  if (!in) return status_;
  std::string lt = lower(tok);
  if (lt == "enter" || lt == "_enter") return enter();
  if (in->kind != InputKind::Text && setOption(tok)) return status_;
  if (lt == "undo" && in->kind == InputKind::Point && in->repeat && !repeatPoints_.empty()) {
    repeatPoints_.pop_back();
    lastPoint_ = repeatPoints_.empty() ? std::optional<Vec3>{} : std::optional<Vec3>{repeatPoints_.back()};
    return status_;
  }
  switch (in->kind) {
    case InputKind::Point: {
      auto p = parsePoint(tok, cplane, lastPoint_ ? lastPoint_ : anchor_);
      if (!p && in->repeat && (int)repeatPoints_.size() >= in->minCount) {
        enter();
        return feedToken(tok);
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
      if (!parseDouble(tok, d)) {
        // Allow a distance to be given as two points "p1 p2"? Keep simple: numbers only.
        say("Type a number");
        return status_;
      }
      refPoint_.reset();
      values_[index_++] = d;
      return status_;
    }
    case InputKind::Text:
      values_[index_++] = tok;
      return status_;
    case InputKind::Choice: {
      for (auto& c : in->choices)
        if (lower(c) == lt || lower(c).rfind(lt, 0) == 0) {
          values_[index_++] = c;
          return status_;
        }
      say("Choose one of the options");
      return status_;
    }
    case InputKind::Objects: {
      bool objectToken = tok[0] == '#' || lt == "all" || lt == "last" || lt == "selected" || lt == "sel";
      if (!objectToken && (int)repeatObjects_.size() >= std::max(1, in->minCount)) {
        // The object list is finished; this token belongs to the next input.
        enter();
        return feedToken(tok);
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
        ids.assign(doc_.selection().begin(), doc_.selection().end());
      } else {
        std::string t = tok[0] == '#' ? tok.substr(1) : tok;
        double d;
        auto dotE = lower(t).find(".e");
        auto dotF = lower(t).find(".f");
        if (dotF != std::string::npos) {  // #5.f2: face 2 of object 5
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
      }
      return feedObjects(ids);
    }
  }
  return status_;
}

CommandSession::Status CommandSession::feedPoint(const Vec3& p) {
  auto* in = currentInput();
  if (!in) return status_;
  if (in->kind != InputKind::Point) {
    // A click while a number is wanted: the distance from the last point, or for an angle
    // or a ratio, two clicks measured about it.
    if (in->kind == InputKind::Number && lastPoint_) {
      if (in->measure != InputSpec::Measure::Distance && !refPoint_) {
        if ((p - *lastPoint_).length() > 1e-9) refPoint_ = p;
        return status_;
      }
      auto v = measured(p);
      if (!v) return status_;
      values_[index_++] = *v;
      refPoint_.reset();
      if (in->measure == InputSpec::Measure::Distance) lastPoint_ = p;
      return advance();
    }
    return status_;
  }
  lastPoint_ = p;
  if (in->repeat) {
    repeatPoints_.push_back(p);
    return status_;
  }
  values_[index_++] = p;
  return advance();
}

std::optional<double> CommandSession::measured(const Vec3& p) const {
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Number || !lastPoint_) return std::nullopt;
  Vec3 d = p - *lastPoint_;
  if (in->measure == InputSpec::Measure::Distance) return d.length();
  if (!refPoint_) return std::nullopt;
  Vec3 r = *refPoint_ - *lastPoint_;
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
  auto* in = currentInput();
  if (!in || in->kind != InputKind::Objects) return status_;
  int hiddenOrLocked = 0;
  for (auto id : ids) {
    auto o = doc_.get(refObject(id));
    if (!o) continue;
    if (!in->anyState && !doc_.isSelectable(*o)) {
      ++hiddenOrLocked;
      continue;
    }
    if (isSubRef(id)) {
      if (isFaceRef(id) ? !in->acceptFaces : !in->acceptEdges) continue;
      Object edge;
      try {
        edge.shape = shapeOfRef(doc_, id);
      } catch (const std::exception&) {
        continue;
      }
      if (in->filter && !in->filter(edge)) continue;
    } else if (in->filter && !in->filter(*o)) {
      continue;
    }
    if (std::find(repeatObjects_.begin(), repeatObjects_.end(), id) == repeatObjects_.end()) repeatObjects_.push_back(id);
  }
  if (hiddenOrLocked && repeatObjects_.empty())
    say(hiddenOrLocked == 1 ? "That object is hidden or locked (Show, Unlock)" : "Those objects are hidden or locked (Show, Unlock)");
  if (!in->repeat && (int)repeatObjects_.size() >= in->minCount) {
    values_[index_++] = repeatObjects_;
    repeatObjects_.clear();
    return advance();
  }
  return status_;
}

CommandSession::Status CommandSession::enter() {
  auto* in = currentInput();
  if (!in) return status_;
  if (in->repeat && in->kind == InputKind::Point) {
    if ((int)repeatPoints_.size() < in->minCount) {
      say("Need at least " + std::to_string(in->minCount) + " points");
      return status_;
    }
    values_[index_++] = repeatPoints_;
    repeatPoints_.clear();
    return advance();
  }
  if (in->kind == InputKind::Objects) {
    if ((int)repeatObjects_.size() < in->minCount) {
      if (in->minCount == 0) {
        values_[index_++] = std::vector<ObjectId>{};
        return advance();
      }
      say("Select at least " + std::to_string(in->minCount) + " object" + (in->minCount == 1 ? "" : "s"));
      return status_;
    }
    values_[index_++] = repeatObjects_;
    repeatObjects_.clear();
    return advance();
  }
  if (!in->defaultValue.empty()) {
    std::string d = in->defaultValue;
    feedToken(d);
    return advance();
  }
  if (in->minCount == 0) {
    ++index_;
    return advance();
  }
  say(in->prompt + " is needed");
  return status_;
}

CommandSession::Status CommandSession::cancel() {
  if (status_ == Status::Collecting) say("Cancelled");
  status_ = Status::Cancelled;
  repeatPoints_.clear();
  repeatObjects_.clear();
  return status_;
}

CommandSession::Status CommandSession::execute() {
  CommandContext ctx(doc_, cplane, values_, print_);
  const bool modifies = def_->modifiesDocument;
  try {
    if (modifies) doc_.begin(def_->name);
    def_->run(ctx);
    if (modifies && !replaying_) history::afterCommand(doc_, *def_, values_, cplane, ctx.created, print_);
    if (modifies) doc_.commit();
    created_ = ctx.created;
    if (!created_.empty()) doc_.setLastCreated(created_);
    if (ctx.cplaneChanged) {
      cplaneChanged_ = true;
      newCPlane_ = ctx.newCPlane;
      if (ctx.newCPlane) cplane = *ctx.newCPlane;
    }
    if (!created_.empty()) doc_.selectOnly(created_);
    if (!ctx.resultMessage.empty()) say(ctx.resultMessage);
    status_ = Status::Done;
  } catch (const std::exception& e) {
    if (modifies) doc_.rollback();
    say(def_->name + ": " + e.what());
    status_ = Status::Failed;
  } catch (...) {
    if (modifies) doc_.rollback();
    say(def_->name + ": the geometry kernel reported an error");
    status_ = Status::Failed;
  }
  return status_;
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
  s.values_.resize(def.inputs.size());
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
    bool canEnter = !in->defaultValue.empty() || in->repeat || in->minCount == 0 ||
                    (in->kind == InputKind::Objects && !repeatObjects_.empty());
    if (!canEnter) break;
    // Enter that doesn't move on (too few objects picked) would only repeat the same complaint: stop.
    std::string before = prompt();
    enter();
    if (status_ == Status::Collecting && currentInput() == in && prompt() == before) break;
  }
  return status_;
}

}  // namespace ak
