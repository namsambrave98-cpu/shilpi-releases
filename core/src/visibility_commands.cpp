// Hiding, showing, locking and isolating objects (Hide, Show, Lock, Unlock, Isolate ...).
// A hidden object is not drawn, picked or exported as visible; a locked one is drawn
// and snapped to, but cannot be picked or changed until it is unlocked.
#include <akriti/commands.hpp>

#include "command_helpers.hpp"

#include <functional>
#include <set>
#include <string>

namespace ak {

using namespace cmdutil;

namespace {

std::string count(int n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// Change every object for which `pick` says yes; returns how many changed.
int change(CommandContext& c, const std::function<bool(const Object&)>& pick, const std::function<void(Object&)>& edit) {
  int n = 0;
  for (auto id : c.doc().objectIds()) {
    auto o = c.doc().get(id);
    if (!o || !pick(*o)) continue;
    Object copy = *o;
    edit(copy);
    c.doc().replace(id, copy);
    c.doc().select(id, false);
    ++n;
  }
  return n;
}

InputSpec anyStateObjs(const std::string& prompt, std::function<bool(const Object&)> filter) {
  InputSpec s = objs(prompt, std::move(filter));
  s.anyState = true;
  return s;
}

}  // namespace

void registerVisibilityCommands(CommandRegistry& r) {
  add(r, {"Hide", {}, "Hide objects (Show brings them back)", "Visibility", Persona::All, {objs("Objects to hide")},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [](Object& o) { o.hidden = 1; });
            c.resultMessage = "Hid " + count(n, "object") + ". Show brings them back.";
          }});
  add(r, {"Show", {}, "Show every hidden object", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int n = change(c, [](const Object& o) { return o.hidden != 0; }, [](Object& o) { o.hidden = 0; });
            c.resultMessage = n ? "Showed " + count(n, "object") : "Nothing is hidden";
          }});
  add(r, {"ShowSelected", {}, "Show some of the hidden objects", "Visibility", Persona::All,
          {anyStateObjs("Hidden objects to show", [](const Object& o) { return o.hidden != 0; })},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [](Object& o) { o.hidden = 0; });
            c.resultMessage = "Showed " + count(n, "object");
          }});
  add(r, {"HideSwap", {}, "Hide what is shown and show what is hidden", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int shown = 0, hid = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!o) continue;
              Object copy = *o;
              if (o->hidden) copy.hidden = 0, ++shown;
              else if (c.doc().isVisible(*o)) copy.hidden = 1, ++hid;
              else continue;  // on a layer that is off: leave it alone
              c.doc().replace(id, copy);
              c.doc().select(id, false);
            }
            c.resultMessage = "Showed " + count(shown, "object") + ", hid " + count(hid, "object");
          }});
  add(r, {"Lock", {}, "Lock objects: you still see and snap to them, but cannot pick them", "Visibility",
          Persona::All, {objs("Objects to lock")},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [](Object& o) { o.locked = 1; });
            c.resultMessage = "Locked " + count(n, "object") + ". Unlock frees them.";
          }});
  add(r, {"Unlock", {}, "Unlock every locked object", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int n = change(c, [](const Object& o) { return o.locked != 0; }, [](Object& o) { o.locked = 0; });
            c.resultMessage = n ? "Unlocked " + count(n, "object") : "Nothing is locked (a locked layer stays locked)";
          }});
  add(r, {"UnlockSelected", {}, "Unlock some of the locked objects", "Visibility", Persona::All,
          {anyStateObjs("Locked objects to unlock", [](const Object& o) { return o.locked != 0; })},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [](Object& o) { o.locked = 0; });
            c.resultMessage = "Unlocked " + count(n, "object");
          }});
  add(r, {"LockSwap", {}, "Lock what is free and free what is locked", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int freed = 0, locked = 0;
            for (auto id : c.doc().objectIds()) {
              auto o = c.doc().get(id);
              if (!o || !c.doc().isVisible(*o)) continue;
              Object copy = *o;
              if (o->locked) copy.locked = 0, ++freed;
              else copy.locked = 1, ++locked;
              c.doc().replace(id, copy);
              c.doc().select(id, false);
            }
            c.resultMessage = "Unlocked " + count(freed, "object") + ", locked " + count(locked, "object");
          }});
  add(r, {"Isolate", {}, "Hide everything except the chosen objects (Unisolate brings it back)",
          "Visibility", Persona::All, {objs("Objects to keep in view")},
          [](CommandContext& c) {
            std::set<ObjectId> keep;
            for (auto id : c.objects(0)) keep.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return !keep.count(o.id) && !o.hidden && c.doc().isVisible(o); },
                           [](Object& o) { o.hidden = 2; });
            for (auto id : keep) c.doc().select(id, true);
            c.resultMessage = "Hid " + count(n, "other object") + ". Unisolate brings them back.";
          }});
  add(r, {"Unisolate", {}, "Show the objects that Isolate hid", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int n = change(c, [](const Object& o) { return o.hidden == 2; }, [](Object& o) { o.hidden = 0; });
            c.resultMessage = n ? "Showed " + count(n, "object") : "Nothing was isolated";
          }});
  add(r, {"IsolateLock", {}, "Lock everything except the chosen objects (UnisolateLock frees it)", "Visibility",
          Persona::All, {objs("Objects to keep free")},
          [](CommandContext& c) {
            std::set<ObjectId> keep;
            for (auto id : c.objects(0)) keep.insert(refObject(id));
            int n = change(c, [&](const Object& o) { return !keep.count(o.id) && !o.locked && c.doc().isVisible(o); },
                           [](Object& o) { o.locked = 2; });
            for (auto id : keep) c.doc().select(id, true);
            c.resultMessage = "Locked " + count(n, "other object") + ". UnisolateLock frees them.";
          }});
  add(r, {"UnisolateLock", {}, "Unlock the objects that IsolateLock locked", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int n = change(c, [](const Object& o) { return o.locked == 2; }, [](Object& o) { o.locked = 0; });
            c.resultMessage = n ? "Unlocked " + count(n, "object") : "Nothing was locked by IsolateLock";
          }});
}

}  // namespace ak
