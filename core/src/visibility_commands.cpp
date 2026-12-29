// Hiding, showing, locking and isolating objects (Hide, Show, Lock, Unlock, Isolate ...).
// A hidden object is not drawn, picked or exported as visible; a locked one is drawn
// and snapped to, but cannot be picked or changed until it is unlocked.
#include <akriti/edge_looks.hpp>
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

// A set hidden or locked under a name is remembered on its objects, so it is saved with the file.
void markSet(Object& o, const char* key, const std::string& name) {
  if (name.empty()) o.userText.erase(key);
  else o.userText[key] = name;
}

InputSpec setNamed(const std::string& prompt) {
  InputSpec s = objs(prompt);
  s.options = {OptionSpec::text("Name", "", false)};
  return s;
}

void registerVisibilityCommands(CommandRegistry& r) {
  add(r, {"Hide", {}, "Hide objects (Show brings them back; Name= keeps them as a set for ShowNamed)", "Visibility", Persona::All, {setNamed("Objects to hide")},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            const std::string name = c.a().opt("Name");
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [&](Object& o) { o.hidden = 1, markSet(o, "HiddenSet", name); });
            c.resultMessage = "Hid " + count(n, "object") + (name.empty() ? ". Show brings them back." : " as " + name + ". ShowNamed brings them back.");
          }});
  add(r, {"ShowNamed", {}, "Show the objects that were hidden under a name", "Visibility", Persona::All, {InputSpec{InputKind::Text, "Name of the hidden set"}},
          [](CommandContext& c) {
            const std::string name = c.text(0);
            int n = change(c, [&](const Object& o) { return o.hidden != 0 && o.userText.count("HiddenSet") && o.userText.at("HiddenSet") == name; },
                           [](Object& o) { o.hidden = 0; });
            if (!n) throw GeometryError("nothing hidden has the name " + name);
            c.resultMessage = "Showed " + count(n, "object");
          }});
  add(r, {"Show", {}, "Show every hidden object", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            int n = change(c, [](const Object& o) { return o.hidden != 0; }, [](Object& o) { o.hidden = 0; });
            c.resultMessage = n ? "Showed " + count(n, "object") : "Nothing is hidden";
          }});
  add(r, {"UnhideEdges", {}, "Draw the hidden and softened edges again, of the selected objects or of all", "Visibility", Persona::All, {},
          [](CommandContext& c) {
            const std::set<ObjectId> picked(c.doc().selection().begin(), c.doc().selection().end());
            int n = change(c, [&](const Object& o) { return (picked.empty() || picked.count(o.id)) && (o.userText.count("HiddenEdges") || o.userText.count("SoftEdges")); },
                           [](Object& o) { edgelooks::showAll(o); });
            c.resultMessage = n ? "Showed the edges of " + count(n, "object") : "No edges are hidden";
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
  add(r, {"Lock", {}, "Lock objects: you still see and snap to them, but cannot pick them (Name= keeps them as a set for UnlockNamed)", "Visibility",
          Persona::All, {setNamed("Objects to lock")},
          [](CommandContext& c) {
            std::set<ObjectId> ids;
            for (auto id : c.objects(0)) ids.insert(refObject(id));
            const std::string name = c.a().opt("Name");
            int n = change(c, [&](const Object& o) { return ids.count(o.id) > 0; }, [&](Object& o) { o.locked = 1, markSet(o, "LockedSet", name); });
            c.resultMessage = "Locked " + count(n, "object") + (name.empty() ? ". Unlock frees them." : " as " + name + ". UnlockNamed frees them.");
          }});
  add(r, {"UnlockNamed", {}, "Unlock the objects that were locked under a name", "Visibility", Persona::All, {InputSpec{InputKind::Text, "Name of the locked set"}},
          [](CommandContext& c) {
            const std::string name = c.text(0);
            int n = change(c, [&](const Object& o) { return o.locked != 0 && o.userText.count("LockedSet") && o.userText.at("LockedSet") == name; },
                           [](Object& o) { o.locked = 0; });
            if (!n) throw GeometryError("nothing locked has the name " + name);
            c.resultMessage = "Unlocked " + count(n, "object");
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
            // Locked objects stay, as they do in Rhino.
            int n = change(c, [&](const Object& o) { return !keep.count(o.id) && !o.hidden && !c.doc().isLocked(o) && c.doc().isVisible(o); },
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
  // View and display commands: they act on the app's viewports, so the app runs them;
  // here they are listed so the command line knows and completes them.
  static const std::pair<const char*, const char*> views[] = {
      {"Zoom", "Zoom the active view: Extents, All, Selected, In, Out, Factor <n> or Target"},
      {"ZoomNaked", "Zoom to the naked edges of the selected objects"},
      {"ZoomLens", "Set the active perspective view's lens length in mm"},
      {"PerspectiveAngle", "Set the active perspective view's angle in degrees"},
      {"Pan", "Move the active view Left, Right, Up or Down"},
      {"RotateView", "Turn the active view Left, Right, Up or Down by some degrees"},
      {"RotateCamera", "Turn the camera Left, Right, Up or Down by some degrees"},
      {"MoveTargetToObjects", "Centre the active view on the selected objects"},
      {"SetView", "Look from Top, Bottom, Left, Right, Front, Back or Perspective"},
      {"Plan", "Look straight down on the construction plane"},
      {"Isometric", "A parallel isometric view from SW, SE, NE or NW"},
      {"Parallel", "Draw the active perspective view without perspective"},
      {"Perspective", "Draw the active view in perspective"},
      {"Scene", "Save, Update, Restore, Next, Previous, Play, Rename, Delete or List scenes: the camera, hidden objects, layers, clipping planes, display mode and sun under one name"},
      {"Scenes", "Show the Scenes panel"},
      {"NamedView", "Save, Restore, Delete or List named views (kept in the file)"},
      {"UndoView", "Go back to the previous view"},
      {"RedoView", "Go forward to the next view"},
      {"MaxViewport", "Show the active view alone, or all four again"},
      {"Maximize", "Show the active view alone, or all four again"},
      {"OneView", "Show the active view alone, or all four again"},
      {"4View", "Four views: Top, Front, Right and Perspective"},
      {"NextViewport", "Make the next view active"},
      {"PrevViewport", "Make the previous view active"},
      {"SetActiveViewport", "Make a view active by its name"},
      {"SetMaximizedViewport", "Show one view alone, by its name"},
      {"LockViewport", "Stop the active view from being turned, moved or zoomed"},
      {"SynchronizeViews", "Give the parallel views the active view's centre and scale"},
      {"CopyCPlaneToAll", "Use the active view's construction plane in every view"},
      {"SynchronizeCPlanes", "Use the active view's construction plane in every view"},
      {"ToggleLeftSidebar", "Show or hide the tool palette"},
      {"ToggleRightSidebar", "Show or hide the side panel"},
      {"Fullscreen", "Fill the screen with the window, or restore it"},
      {"Grid", "Turn the active view's grid on or off"},
      {"Shade", "Turn shading in the active view on or off"},
      {"ShowDir", "Show the direction of curves and the normals of surfaces"},
      {"ShowDirOff", "Hide the direction arrows"},
      {"ShowEnds", "Show where curves end"},
      {"ShowEndsOff", "Hide curve ends"},
      {"Ortho", "Turn ortho on or off (F8)"},
      {"SetOrtho", "Turn ortho on or off (F8)"},
      {"Osnap", "Turn object snaps on or off"},
      {"DisableOsnap", "Turn object snaps on or off"},
      {"Snap", "Turn grid snap on or off"},
      {"SetSnap", "Turn grid snap on or off"},
      {"SnapSize", "Set the grid snap spacing"},
      {"SnapToOccluded", "Also snap to points hidden behind surfaces"},
      {"Gumball", "Turn the gumball on or off"},
      {"GumballAlignment", "Align the gumball to the construction plane or the world"},
      {"SelectionFilter", "Turn the selection filter on or off"},
      {"SelectionFilterEnable", "Turn the selection filter on or off"},
      {"SelectionFilterToggle", "Turn the selection filter on or off"},
      {"SelectionFilterEdges", "Allow or stop picking edges"},
      {"SelectionFilterFaces", "Allow or stop picking faces"},
      {"ViewCaptureToFile", "Save a picture of the active view as PNG (optionally a size factor)"},
      {"CommandHistory", "List the recent commands"},
      {"CommandList", "Count the commands by group"},
      {"Commands", "Count the commands by group"},
      {"Help", "Explain a command: Help <name>"},
      {"CommandHelp", "Explain a command: CommandHelp <name>"},
      {"Repeat", "Run the last command again"}};
  for (auto& [n, help] : views)
    add(r, {n, {}, help, "View", Persona::All, {},
            [](CommandContext&) { throw GeometryError("this works in the app's viewports"); }, false});
}

}  // namespace ak
