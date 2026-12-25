// History: record how outputs were made and remake them when their inputs change.
// Also the commands History, HistoryUpdate, HistoryPurge, SelChildren and SelParents.
#include <akriti/work.hpp>
#include <akriti/annotation.hpp>
#include <akriti/cage.hpp>
#include <akriti/history.hpp>

#include "command_helpers.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <random>

namespace ak::history {

namespace {

bool gRecording = false;
bool gUpdating = true;
int gDepth = 0;  // remakes inside remakes (chains of history)
std::set<ObjectId> gRemade;  // outputs remade during the running command: not edits by hand

std::uint64_t newGroup() {
  static std::mt19937_64 rng(std::uint64_t(std::chrono::steady_clock::now().time_since_epoch().count()) ^ 0x9e3779b97f4a7c15ull);
  std::uint64_t g = 0;
  while (g == 0) g = rng();
  return g;
}

HistoryValue toHistory(const InputValue& v) {
  HistoryValue h;
  if (auto p = std::get_if<Vec3>(&v)) h.kind = HistoryValue::Point, h.nums = {p->x, p->y, p->z};
  else if (auto d = std::get_if<double>(&v)) h.kind = HistoryValue::Number, h.nums = {*d};
  else if (auto t = std::get_if<std::string>(&v)) h.kind = HistoryValue::Text, h.text = *t;
  else if (auto ids = std::get_if<std::vector<ObjectId>>(&v)) h.kind = HistoryValue::Objects, h.ids = *ids;
  else if (auto ps = std::get_if<std::vector<Vec3>>(&v)) {
    h.kind = HistoryValue::Points;
    for (auto& p : *ps) h.nums.insert(h.nums.end(), {p.x, p.y, p.z});
  }
  return h;
}

InputValue fromHistory(const HistoryValue& h) {
  switch (h.kind) {
    case HistoryValue::Point:
      if (h.nums.size() >= 3) return Vec3{h.nums[0], h.nums[1], h.nums[2]};
      break;
    case HistoryValue::Number:
      if (!h.nums.empty()) return h.nums[0];
      break;
    case HistoryValue::Text: return h.text;
    case HistoryValue::Objects: return h.ids;
    case HistoryValue::Points: {
      std::vector<Vec3> ps;
      for (std::size_t i = 0; i + 2 < h.nums.size(); i += 3) ps.push_back({h.nums[i], h.nums[i + 1], h.nums[i + 2]});
      return ps;
    }
    default: break;
  }
  return std::monostate{};
}

// Each group's outputs, in their order.
std::map<std::uint64_t, std::vector<ObjectId>> groups(const Document& doc) {
  std::map<std::uint64_t, std::vector<std::pair<int, ObjectId>>> g;
  for (auto& [id, o] : doc.state().objects)
    if (o->history) g[o->history->group].push_back({o->history->index, id});
  std::map<std::uint64_t, std::vector<ObjectId>> out;
  for (auto& [k, v] : g) {
    std::sort(v.begin(), v.end());
    for (auto& [i, id] : v) out[k].push_back(id);
  }
  return out;
}

void dropHistory(Document& doc, ObjectId id) {
  auto o = doc.get(id);
  if (!o || !o->history) return;
  Object c = *o;
  c.history.reset();
  doc.replace(id, c);
}

// Remake one group. Returns the outputs that changed; throws when it cannot.
std::set<ObjectId> remake(Document& doc, const std::vector<ObjectId>& outputs,
                          const std::function<void(const std::string&)>& print) {
  const HistoryRecord rec = *doc.get(outputs.front())->history;
  const CommandDef* def = CommandRegistry::instance().find(rec.command);
  if (!def) throw GeometryError("the command " + rec.command + " is not known");
  for (auto id : inputsOf(rec))
    if (!doc.get(id)) throw GeometryError("an input was deleted");
  std::vector<InputValue> values;
  for (auto& v : rec.values) values.push_back(fromHistory(v));
  auto sel = doc.selectionInOrder();
  auto last = doc.lastCreated();
  auto made = CommandSession::replay(doc, *def, values, rec.cplane, {});
  std::set<ObjectId> changed;
  for (std::size_t i = 0; i < outputs.size(); ++i) {
    auto old = doc.get(outputs[i]);
    if (!old || !old->history) continue;
    std::size_t k = std::size_t(old->history->index);
    if (k >= made.size()) continue;
    auto fresh = doc.get(made[k]);
    if (!fresh) continue;
    Object o = *old;
    o.shape = fresh->shape;
    o.names = fresh->names;
    if (o.annotation && fresh->annotation) {
      // Where it lies and what it measures are new; its words, style and settings were given by hand.
      Annotation& a = *o.annotation;
      const Annotation& f = *fresh->annotation;
      if (a.textAt && !a.points.empty() && !f.points.empty()) *a.textAt += f.points[0] - a.points[0];
      a.kind = f.kind, a.points = f.points, a.plane = f.plane, a.refs = f.refs, a.ties = f.ties;
      a.measureScale = f.measureScale, a.through = f.through;
      annotation::resolve(doc, a);
      o.shape = drafting::build(a);
    } else if (fresh->annotation) {
      o.annotation = fresh->annotation;
    }
    if (o.drafting && o.drafting->fill && fresh->drafting && fresh->drafting->fill) {
      HatchFill& h = *o.drafting->fill;
      const HatchFill& f = *fresh->drafting->fill;
      h.region = f.region, h.source = f.source;
      if (std::abs(h.plane.normal().dot(f.plane.normal())) < 1 - 1e-9 || std::abs((f.plane.origin - h.plane.origin).dot(f.plane.normal())) > 1e-6) h.plane = f.plane;
      hatching::rebuild(doc, o);
    }
    doc.replace(outputs[i], o);
    changed.insert(outputs[i]);
    gRemade.insert(outputs[i]);
  }
  for (auto id : made) doc.remove(id);
  std::vector<ObjectId> keep;
  for (auto id : sel)
    if (doc.get(id)) keep.push_back(id);
  doc.selectOnly(keep);
  doc.setLastCreated(last);
  (void)print;
  return changed;
}

}  // namespace

bool recording() { return gRecording; }
void setRecording(bool on) { gRecording = on; }
bool updating() { return gUpdating; }
void setUpdating(bool on) { gUpdating = on; }

std::set<ObjectId> inputsOf(const HistoryRecord& r) {
  std::set<ObjectId> s;
  for (auto& v : r.values)
    if (v.kind == HistoryValue::Objects)
      for (auto id : v.ids) s.insert(refObject(id));
  return s;
}

void update(Document& doc, std::set<ObjectId> changed, const std::function<void(const std::string&)>& print) {
  if (gDepth > 0) return;
  // After a hand edit in the window this is not yet beside it. It is not one to stop half way:
  // the edit that led here is already made.
  if (!work::current() && work::interactive())
    return work::run("Updating history", [&] { update(doc, changed, print); }, work::Stop::No);
  gRemade.clear();
  const auto bent = cage::follow(doc, changed, print);  // what sits in a cage follows it
  changed.insert(bent.begin(), bent.end());
  if (!gUpdating || changed.empty()) return;
  ++gDepth;
  try {
    // Remake groups whose inputs changed; their outputs may be inputs of others, so go on
    // until nothing more changes (a chain is at most 20 deep).
    std::set<std::uint64_t> done;
    for (int round = 0; round < 20 && !changed.empty(); ++round) {
      std::set<ObjectId> next;
      for (auto& [g, outs] : groups(doc)) {
        if (done.count(g) || outs.empty()) continue;
        auto rec = doc.get(outs.front())->history;
        auto ins = inputsOf(*rec);
        bool hit = false;
        for (auto id : ins) hit |= changed.count(id) > 0;
        if (!hit) continue;
        done.insert(g);
        try {
          auto c = remake(doc, outs, print);
          next.insert(c.begin(), c.end());
        } catch (const std::exception& e) {
          for (auto id : outs) dropHistory(doc, id);
          if (print) print(std::string("History broken for ") + rec->command + ": " + e.what());
        }
      }
      changed = std::move(next);
    }
  } catch (...) {
    --gDepth;
    throw;
  }
  --gDepth;
}

void afterCommand(Document& doc, const CommandDef& def, const std::vector<InputValue>& values, const Plane& cplane,
                  const std::vector<ObjectId>& created, const std::function<void(const std::string&)>& print) {
  if (gDepth > 0) return;
  struct Forget { ~Forget() { gRemade.clear(); } } forget;  // also when a stop cuts this short
  std::set<ObjectId> changed = doc.changedInTransaction();
  std::set<ObjectId> inputs;
  bool hasObjectInput = false;
  for (auto& v : values)
    if (auto ids = std::get_if<std::vector<ObjectId>>(&v)) {
      hasObjectInput = true;
      for (auto id : *ids) inputs.insert(refObject(id));
    }
  std::set<ObjectId> fresh;
  if (gRecording && hasObjectInput && !created.empty()) {
    // A command that changed or used up one of its own inputs cannot be run again from them: with
    // history it would act a second time on what it had already cut.
    bool inPlace = false;
    for (auto id : created) inPlace |= inputs.count(id) > 0;
    for (auto id : inputs) inPlace |= changed.count(id) > 0 || !doc.get(id);
    if (!inPlace) {
      HistoryRecord rec;
      rec.command = def.name;
      rec.cplane = cplane;
      for (auto& v : values) rec.values.push_back(toHistory(v));
      rec.group = newGroup();
      for (std::size_t i = 0; i < created.size(); ++i) {
        auto o = doc.get(created[i]);
        if (!o) continue;
        Object c = *o;
        rec.index = int(i);
        c.history = rec;
        doc.replace(created[i], c);
        fresh.insert(created[i]);
      }
    }
  }
  // An output changed by a command of its own no longer follows its inputs, unless only its looks
  // changed: the words and settings of a dimension, the pattern of a hatch.
  auto looksOnly = [&](const Object& o) {
    auto* was = doc.committed().objects.get(o.id);
    if (!was) return false;
    if (o.annotation && (*was)->annotation) return o.annotation->points == (*was)->annotation->points && o.annotation->plane == (*was)->annotation->plane;
    auto fill = [](const Object& x) { return x.drafting && x.drafting->fill ? &*x.drafting->fill : nullptr; };
    auto *a = fill(o), *b = fill(**was);
    return a && b && a->region.IsSame(b->region);
  };
  for (auto id : changed) {
    if (fresh.count(id) || gRemade.count(id)) continue;
    if (auto o = doc.get(id); o && o->history && !looksOnly(*o)) dropHistory(doc, id);
  }
  gRemade.clear();
  update(doc, changed, print);
  gRemade.clear();
  // Fields that count what there is; all the rest follows when the change is finished (annotation::follow).
  if (auto now = doc.changedInTransaction(); !now.empty()) annotation::refresh(doc, now);
}

int updateAll(Document& doc, const std::function<void(const std::string&)>& print) {
  int n = 0;
  ++gDepth;
  struct Back {  // also when Esc stops a remake
    int before = std::uncaught_exceptions();
    ~Back() {
      --gDepth;
      if (std::uncaught_exceptions() > before) gRemade.clear();
    }
  } back;
  for (auto& [g, outs] : groups(doc)) {
    if (outs.empty()) continue;
    try {
      remake(doc, outs, print);
      ++n;
    } catch (const std::exception& e) {
      auto rec = doc.get(outs.front())->history;
      for (auto id : outs) dropHistory(doc, id);
      if (print) print(std::string("History broken for ") + rec->command + ": " + e.what());
    }
  }
  return n;
}

}  // namespace ak::history

namespace ak {

using namespace cmdutil;

void registerHistoryCommands(CommandRegistry& r) {
  add(r, {"History", {}, "Record history (outputs follow their inputs) and remake outputs when inputs change",
          "General", Persona::All,
          {choice("Record history", {"Yes", "No", "Toggle"}, "Toggle"), choice("Update outputs", {"Yes", "No"}, "Yes")},
          [](CommandContext& c) {
            std::string rec = c.text(0);
            history::setRecording(rec == "Yes" ? true : rec == "No" ? false : !history::recording());
            history::setUpdating(c.text(1) == "Yes");
            c.resultMessage = std::string("History: recording ") + (history::recording() ? "on" : "off") +
                              ", updating " + (history::updating() ? "on" : "off");
          },
          false});
  add(r, {"DimensionsFollow", {"AssociativeDimensions"}, "Tie new dimensions to the corners, edges and centres they are placed on, so that they follow them", "General", Persona::All,
          {choice("New dimensions follow what they measure", {"Yes", "No", "Toggle"}, "Toggle")},
          [](CommandContext& c) {
            annotation::setTying(c.text(0) == "Yes" ? true : c.text(0) == "No" ? false : !annotation::tying());
            c.resultMessage = annotation::tying() ? "New dimensions follow what they measure" : "New dimensions stand alone";
          },
          false});
  add(r, {"HistoryUpdate", {}, "Remake every object that has history from its inputs now", "General", Persona::All, {},
          [](CommandContext& c) {
            int n = history::updateAll(c.doc(), [&](const std::string& m) { c.print(m); });
            c.resultMessage = "Remade " + std::to_string(n) + " group" + (n == 1 ? "" : "s") + " of outputs";
          }});
  add(r, {"HistoryPurge", {}, "Forget the history of objects: they stop following their inputs", "General",
          Persona::All, {objs("Objects with history", [](const Object& o) { return o.history.has_value(); })},
          [](CommandContext& c) {
            int n = 0;
            for (auto id : c.objects(0)) {
              Object o = *c.doc().get(refObject(id));
              o.history.reset();
              c.doc().replace(o.id, o);
              ++n;
            }
            c.resultMessage = "Forgot the history of " + std::to_string(n) + " object" + (n == 1 ? "" : "s");
          }});
  add(r, {"SelChildren", {}, "Select the objects made with history from the selected ones", "Select", Persona::All, {},
          [](CommandContext& c) {
            std::set<ObjectId> parents(c.doc().selection().begin(), c.doc().selection().end());
            int n = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!o || !o->history || !c.doc().isSelectable(*o)) continue;
              for (auto p : history::inputsOf(*o->history))
                if (parents.count(p)) {
                  if (!c.doc().selection().count(id)) ++n;
                  c.doc().select(id);
                  break;
                }
            }
            c.resultMessage = "Added " + std::to_string(n) + " to the selection";
          },
          false});
  add(r, {"SelParents", {}, "Select the inputs the selected objects were made from (with history)", "Select",
          Persona::All, {},
          [](CommandContext& c) {
            std::set<ObjectId> want;
            for (auto id : c.doc().selection())
              if (auto o = c.doc().get(id); o && o->history)
                for (auto p : history::inputsOf(*o->history)) want.insert(p);
            int n = 0;
            for (auto id : want)
              if (auto o = c.doc().get(id); o && c.doc().isSelectable(*o)) {
                if (!c.doc().selection().count(id)) ++n;
                c.doc().select(id);
              }
            c.resultMessage = "Added " + std::to_string(n) + " to the selection";
          },
          false});
}

}  // namespace ak
