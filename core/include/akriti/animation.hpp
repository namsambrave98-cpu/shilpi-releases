// Animations: a camera that turns or travels, or a sun that moves, as numbered pictures.
// Kept in the document (note "render.animation").
#pragma once

#include <akriti/lighting.hpp>

namespace ak::animation {

struct Animation {
  enum Kind { None, Turntable, Path, Flythrough, OneDay, Seasonal } kind = None;
  int frames = 36;
  ObjectId camera = kNoObject, target = kNoObject;   // curves the eye and what it looks at travel along
  double turn = 360;                                 // degrees, Turntable
  int from[3] = {2026, 6, 21}, to[3] = {2026, 6, 21};
  double hour = 8, until = 18;                       // OneDay; Seasonal uses the first
};
Animation get(const Document& doc);
void set(Document& doc, const Animation& a);

struct Frame {
  double turn = 0;                                   // degrees about what the view looks at
  std::optional<Vec3> eye, target;
  std::optional<lighting::Sun> sun;
  std::string label;
};
Frame frame(const Document& doc, const Animation& a, int index);   // from 0

}  // namespace ak::animation
