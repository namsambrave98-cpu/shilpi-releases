// The pictures of a component's dialog: the joint itself, solved once on sample members and
// drawn front and side, with a box for each field set beside what it changes. Nothing is
// copied from anywhere: the drawing is our own component's own shape.
#pragma once

#include <akriti/document.hpp>
#include <akriti/types.hpp>

#include <map>
#include <string>
#include <vector>

namespace ak::steel {

struct PictureLine {
  enum class Role { Existing, Made, Bolt, Weld, Hidden };
  double x0, y0, x1, y1;   // picture units, y downwards
  Role role = Role::Existing;
};

struct PictureField {
  std::string key;
  bool dimension = false;   // drawn as a distance from (x0,y0) to (x1,y1), else a leader to it
  double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
  double bx = 0, by = 0;    // the box's top left corner
};

inline constexpr double kPictureWidth = 640, kPictureHeight = 400, kPictureBoxWidth = 128, kPictureBoxHeight = 24;

struct Picture {
  std::string tab;          // "Picture" (the distances), "Plates", "Bolts", "Welds" ...
  std::vector<PictureLine> lines;
  std::vector<PictureField> fields;
};

// The tab a field belongs under.
std::string dialogTab(const std::string& fieldTab, const std::string& key);
// Empty for a number that is no component.
std::vector<Picture> pictures(int number);

// The members the picture is solved on, as command lines; the last one makes the component.
std::vector<std::string> pictureSample(int number);

}  // namespace ak::steel
