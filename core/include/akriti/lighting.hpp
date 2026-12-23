// Light for Rendered views and pictures: lights in the model, the sun, the surroundings and the
// ground. The settings are kept in the document (notes "render.*"), so they undo and are saved.
#pragma once

#include <akriti/document.hpp>

#include <array>
#include <optional>
#include <string>
#include <vector>

namespace ak::lighting {

// ---- lights in the model ------------------------------------------------------------------------
// Read from the light's lines. Directions are unit vectors.
struct Shape {
  Vec3 at;                    // where it is; the middle of a line or a rectangle
  Vec3 dir{0, 0, -1};         // where it shines
  Vec3 u, v;                  // Rectangular: half its sides; Linear: u is half the line
  double length = 1;          // from the light to what it points at
  double cosRim = 0, cosFull = 0;  // Spot: beyond the first no light, within the second all of it
};
std::optional<Shape> read(const Object& o);
Object make(LightSource::Kind kind, const Shape& s, double size);   // `size`: of a point light's sign and arrowheads
// What falls on a surface facing the light, the sun at 100 % being 1. Nothing beyond a spot's rim.
double strengthAt(const LightSource& l, const Shape& s, const Vec3& p);
Vec3 linear(const Color& c);                // display colour to linear light, 0..1
std::vector<ObjectPtr> lights(const Document& doc);   // that are on and shown
BBox litBox(const Document& doc);                     // round everything shown but the lights

// ---- the sun ------------------------------------------------------------------------------------
struct Sun {
  bool on = true;
  bool byHand = true;                       // else by place and time
  double azimuth = 219.29, altitude = 44.57;  // degrees: clockwise from north, above the horizon
  int year = 2026, month = 6, day = 21;
  double hours = 11;                        // local time
  double zone = 5.5;                        // hours ahead of UTC
  double latitude = 15.49, longitude = 73.83;
  double north = 0;                         // degrees from the model's Y to north, clockwise
  double strength = 100;
  bool operator==(const Sun&) const = default;
};
// Azimuth and altitude at a time and place, good to about a hundredth of a degree.
void solarPosition(const Sun& s, double& azimuth, double& altitude);
Vec3 towards(const Sun& s);                 // from the model towards the sun
Vec3 sunColor(const Sun& s);                // redder and weaker near the horizon; nothing below it
Sun sun(const Document& doc);
void setSun(Document& doc, const Sun& s);

// ---- what is round the model --------------------------------------------------------------------
struct Surroundings {
  enum Kind { Studio, Sky, Plain, Gradient, Picture } kind = Studio;
  Color top{190, 210, 235}, bottom{225, 228, 232};   // Plain takes the first
  std::string picture;                      // kept in the document; laid round as a panorama
  double strength = 100;
  double turn = 0;                          // degrees
  bool operator==(const Surroundings&) const = default;
};
Surroundings surroundings(const Document& doc);
void setSurroundings(Document& doc, const Surroundings& s);
const char* surroundingsName(Surroundings::Kind k);
// Linear light from a direction, without a picture's detail and without the sun's disc.
Vec3 skyAt(const Surroundings& s, const Sun& sun, const Vec3& dir, double rough = 0);

struct Ground {
  bool on = true, automatic = true;         // automatic: under the lowest thing
  double height = 0;
  std::string material;                     // id; empty = plain light grey
  bool shadowOnly = false;                  // only shadows show, over the background
  bool operator==(const Ground&) const = default;
};
Ground ground(const Document& doc);
void setGround(Document& doc, const Ground& g);

// ---- pictures -----------------------------------------------------------------------------------
struct Settings {
  int width = 0, height = 0;                // 0: as large as the view
  int passes = 200;                         // rays for each pixel
  int bounces = 8;
  bool clean = true;                        // take the last noise away
  bool clearBackground = false;             // see-through where nothing is
  double exposure = 0;                      // stops
  double focus = 0;                         // mm from the eye that is sharp; 0: everything is
  double aperture = 0;                      // mm, width of the lens opening
  bool operator==(const Settings&) const = default;
};
Settings settings(const Document& doc);
void setSettings(Document& doc, const Settings& s);

}  // namespace ak::lighting
