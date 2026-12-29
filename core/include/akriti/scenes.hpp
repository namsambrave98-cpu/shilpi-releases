// Scenes: a view of the model kept under a name, with how the model looked then: which objects are hidden, which
// layers are on, what is cut, how it is drawn and where the sun stands. Choosing a scene brings all of that back.
//
// A scene is a named view with more to it. The camera is the note "view:<name>" that NamedView keeps, so named views
// from older files and from SketchUp are scenes too, and what works on named views works on scenes. The rest is in
// "scene:<name>", its small picture in "scenepic:<name>", and their order and pace in "scenes".
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak::scenes {

// What a scene brings back. What it does not is left as it is.
enum Keep : unsigned { kCamera = 1, kHidden = 2, kLayers = 4, kSections = 8, kLook = 16, kSun = 32, kPlane = 64, kAll = 127 };
struct KeepName {
  Keep what;
  const char* key;    // in commands and files
  const char* label;
  const char* help;
};
const std::vector<KeepName>& keepNames();
std::string keepText(unsigned keep);                    // "Camera,Hidden"
std::optional<unsigned> keepFrom(const std::string& text);   // also "All"; nothing when a word is not one of them

// How the view is drawn.
struct Look {
  std::string mode = "Shaded";      // Wireframe, Shaded, Rendered, Ghosted
  bool grid = true, axes = true, edges = true, shadows = true, ground = true;
  bool operator==(const Look&) const = default;
};

struct Scene {
  std::string name, about;
  unsigned keep = kAll;
  bool play = true;                 // shown when the scenes are played
  std::string camera;               // as NamedView writes it
  std::string plane;                // the construction plane: origin, x axis, y axis
  std::vector<ObjectId> hidden;
  std::map<std::string, bool> layers;   // on or off, by path
  std::vector<ObjectId> cuts;       // the clipping planes that were on
  Look look;
  std::string sun;                  // the note the sun is kept in; empty: as it is without one
  std::string picture;              // a small one of it, a JPEG file
  bool operator==(const Scene&) const = default;
};

std::vector<std::string> names(const Document& doc);      // in their order
std::optional<Scene> get(const Document& doc, const std::string& name);
std::string freeName(const Document& doc);                // "Scene 1", "Scene 2" ...

// The model as it is now, for the parts of a scene that are not the view's.
void take(const Document& doc, Scene& s);
// Keeps a scene, in place of one with its name, or after `after` (else last) when it is new. One undo step.
void put(Document& doc, const Scene& s, const std::string& after = {});
// Hidden objects, layers, clipping planes and the sun as they were; one undo step, and none when nothing differs.
// Returns whether anything changed. Objects and layers made since then stay as they are, but come out of hiding.
// `quiet`: Undo takes it back with the step before, for scenes that follow one another by themselves.
bool apply(Document& doc, const Scene& s, bool quiet = false);
void rename(Document& doc, const std::string& from, const std::string& to);   // throws when the name is taken
bool remove(Document& doc, const std::string& name);
void move(Document& doc, const std::string& name, int to);                    // to a place in the order
void picture(Document& doc, const std::string& name, const std::string& file);

// The one before or after, the last leading on to the first; "" when there is none. `playing`: only those that are played.
std::string beside(const Document& doc, const std::string& name, int step, bool playing = false);

// How scenes follow one another.
struct Pace {
  double change = 0.8;              // seconds the camera takes from one to the next; 0: at once
  double wait = 2;                  // seconds a scene stands while they are played
  bool operator==(const Pace&) const = default;
};
Pace pace(const Document& doc);
void setPace(Document& doc, const Pace& p);

}  // namespace ak::scenes
