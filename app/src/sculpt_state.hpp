// What the Sculpt tools keep: the settings (they last from one sculpt to the next) and, while a
// mesh is being sculpted, the work itself. The App methods are in sculpt_app.cpp.
#pragma once

#include <akriti/mesh.hpp>
#include <akriti/render/sculpt_layer.hpp>
#include <akriti/sculpt/session.hpp>

#include <imgui.h>

#include <deque>
#include <memory>
#include <random>
#include <string>
#include <vector>

namespace ak::app {

enum class StrokeKind { Dots, DragRect, Spray };

struct SculptSettings {
  sculpt::Brush brush = sculpt::Brush::Standard;
  static constexpr int kBrushes = int(sculpt::Brush::Count);
  float size = 60;                   // Draw Size: radius on screen, at 100 % display scale
  float intensity[kBrushes];         // Z intensity, per brush
  float focal[kBrushes];             // focal shift, per brush
  int alpha[kBrushes];               // -1 none
  bool subtract = false;             // ZSub
  bool frontOnly = true;
  bool pressureSize = false, pressureIntensity = true;
  StrokeKind stroke = StrokeKind::Dots;
  float spacing = 0.15f;             // of the radius
  bool lazy = false;
  float lazyRadius = 20;
  bool turnAlpha = false;            // the alpha follows the stroke
  bool spin = false;                 // each stamp turned by chance
  bool symX = true, symY = false, symZ = false;
  int radial = 1, radialAxis = 2;
  bool worldCentre = false;          // mirror about the world origin instead of the mesh's middle
  bool dyntopo = false;              // Sculptris Pro
  int detail = 5;                    // 1 coarse .. 10 fine, relative to the brush
  int dynaResolution = 256;
  bool dynaProject = true;
  int remeshFaces = 10000;
  bool remeshQuads = true;
  float decimatePercent = 25;
  float weldDistance = 0.01f;
  render::Clay clay = render::Clay::RedWax;
  bool polyframe = false, faceted = false;
  SculptSettings();
};

struct SculptStroke {
  bool on = false, orbit = false;
  int view = -1;
  sculpt::Brush brush = sculpt::Brush::Standard;
  float radius = 1;                  // in model units where it began
  float screenRadius = 30;           // pixels
  ImVec2 start{0, 0}, last{0, 0}, lazy{0, 0};
  sculpt::V3 anchor, previous, planeNormal;
  bool applied = false;              // DragRect: a stamp is in place to be taken back
  int dabs = 0;
};

struct SculptState {
  SculptSettings set;
  SculptStroke stroke;
  std::vector<ObjectId> ids;         // the first receives the result
  std::vector<std::uint64_t> revisions;
  MeshPtr original;                  // of the first
  sculpt::TriMesh before;
  std::vector<int> pointOf;
  Vec3 origin;
  std::unique_ptr<sculpt::Session> session;
  std::unique_ptr<render::SculptLayer> layer;
  std::deque<sculpt::Alpha> loaded;  // the user's own alphas (a deque keeps them where they are)
  std::string note;                  // what the last tool said
  std::mt19937 random{1234};
  bool menu = false;                 // the quick menu is asked for
  ImVec2 menuAt{0, 0};
  // the cursor, worked out while the mouse is over a view
  int cursorView = -1;
  ImVec2 cursor{0, 0};

  bool active() const { return session != nullptr; }
  const sculpt::Alpha* alphaAt(int i) const {
    const auto& own = sculpt::builtInAlphas();
    if (i < 0) return nullptr;
    if (std::size_t(i) < own.size()) return &own[std::size_t(i)];
    const std::size_t k = std::size_t(i) - own.size();
    return k < loaded.size() ? &loaded[k] : nullptr;
  }
  int alphaCount() const { return int(sculpt::builtInAlphas().size() + loaded.size()); }
};

}  // namespace ak::app
