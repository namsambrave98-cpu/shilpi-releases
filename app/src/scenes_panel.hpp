// What the Scenes panel keeps while the app runs (scenes_panel.cpp). The scenes themselves are in the document: see
// akriti/scenes.hpp.
#pragma once

#include "render_tools.hpp"

#include <akriti/render/camera.hpp>
#include <akriti/render/viewport.hpp>
#include <akriti/scenes.hpp>

#include <map>
#include <memory>
#include <optional>
#include <string>

namespace ak::app {

struct ScenesState {
  std::string current;                       // chosen last
  // Going from one to the next.
  bool going = false;
  int view = 3;                              // which view goes
  render::Camera from, to, at;               // where it left, where it will be, where it was put last
  render::Camera stood;                      // the view of the scene that shows
  double since = 0, takes = 0;
  bool playing = false;
  double stands = 0;                         // since when the scene shows that is there while they are played
  // The panel.
  std::string renaming, name, dragged;
  bool nameFocus = false, bigPictures = true, reveal = false;
  bool details = false;                      // what the chosen one brings back is on show, under the list
  std::string about, aboutOf;
  struct Shown {
    std::string of;                          // the picture or, without one, the camera it was made for
    ScreenPicture picture;
  };
  std::map<std::string, std::unique_ptr<Shown>> pictures;
  std::unique_ptr<render::ViewportRenderer> small;   // draws them
  int madeAt = -1;                           // at most one a frame
  bool moving() const { return going || playing; }
};

}  // namespace ak::app
