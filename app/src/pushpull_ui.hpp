// The Push Pull mode: SketchUp-style tools, keys and mouse on the 3D screen (pushpull_ui.cpp).
// The modelling itself is in the core (akriti/pushpull.hpp).
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ak::app {

enum class PpTool { Select, Eraser, Paint, Line, Rectangle, Circle, Polygon, Arc, PushPull, Offset, FollowMe, Move, Rotate, Scale, Tape, Protractor, Orbit, Pan, Zoom };

// Where the cursor is held, and what holds it.
struct PpInference {
  bool valid = false;
  Vec3 point;
  std::string kind;                  // "Endpoint", "On face", "On red axis" ...
  unsigned colour = 0;               // ImU32 of its marker
  ObjectId face = kNoObject;         // the flat face under the mouse
  std::optional<Plane> facePlane;
  ObjectId edge = kNoObject;         // the straight edge the point lies on
  Vec3 edgeDir;
  int axis = 0;                      // 1 red, 2 green, 3 blue: along which the point lies from the last one
};

struct PushPullState {
  bool on = false;
  bool tabWas = false;               // the Push Pull tab was open at the last picture
  PpTool tool = PpTool::Select;
  std::vector<Vec3> points;          // given so far by the running tool
  std::optional<Plane> plane;        // drawn on
  std::string typed;                 // the value box
  std::string measure;               // what it shows while nothing is typed
  int axisLock = 0;                  // arrow keys: 1 red, 2 green, 3 blue
  std::optional<Vec3> shiftLock;     // Shift: the direction held
  PpInference hover;
  int view = -1;                     // the view the running step is in
  bool pressed = false;              // the left button went down here and is still down
  float pressX = 0, pressY = 0;

  ObjectId face = kNoObject;         // PushPull, Offset: the face being worked
  std::optional<Plane> faceAt;
  double value = 0;                  // distance, angle or factor so far
  bool keep = false;                 // Ctrl: push-pull leaves the old outline
  bool copy = false;                 // Ctrl: Move and Rotate make copies
  bool centre = false;               // Ctrl: Rectangle and Scale go from the middle
  bool measureOnly = false;          // Ctrl: Tape measures and leaves no guide
  bool switched = false;             // the Ctrl now down has switched one of these
  double lastPush = 0, lastOffset = 0;
  bool onParts = false;              // Move: a face, edge or corner is being moved, not whole objects
  ObjectId hoverPart = kNoObject;    // Move: the one a click would take

  std::vector<ObjectId> ids;         // Move, Rotate, Scale
  // Scale: the grip being dragged on the selection's box; for each of x, y, z which side it is on
  // (-1, 0 or 1). `flat` marks the axes the box has no size along.
  bool stretching = false;
  int grip[3] = {0, 0, 0};
  bool flat[3] = {false, false, false};
  Vec3 boxMin, boxMax;
  Vec3 factors{1, 1, 1};
  ObjectId path = kNoObject;         // Follow Me
  std::vector<std::vector<Vec3>> ghost;  // the lines of what is being moved

  int sides = 6;                     // Polygon
  int paint = 0;                     // index into the swatches

  // Typing just after a step changes it (a distance, "x5" copies): takes the step back and makes it again.
  std::function<bool(const std::string&)> retype;
  std::uint64_t retypeAt = 0;        // the document as the step left it
};

}  // namespace ak::app
