// Tools for texture mapping in the window: the handles in the views (MappingWidget) and
// the editor for unwrapped textures (UVEditor).
#pragma once

#include <akriti/document.hpp>
#include <akriti/mapping.hpp>
#include <akriti/materials.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/gpu.hpp>

#include <imgui.h>

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace ak::app {

// Handles on a planar, box, cylinder or ball mapping: arrows move it, arcs turn it, squares
// on its sides size it. The texture follows while the mouse is down; one drag is one undo step.
class MappingHandles {
 public:
  explicit MappingHandles(Document& doc) : doc_(doc) {}
  // Show them for these objects' channel; false when none has a mapping with a shape.
  bool show(const std::vector<ObjectId>& ids, int channel);
  void hide() { ids_.clear(), drag_ = -1; }
  bool on() const { return !ids_.empty(); }
  int channel() const { return channel_; }
  // Per view, before clicks are looked at: true while the mouse is theirs.
  bool update(const render::Camera& cam, int view, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph, bool hovered);
  void draw(const render::Camera& cam, int view, ImDrawList* dl, ImVec2 p0, float scale, std::uint32_t pw, std::uint32_t ph) const;

 private:
  const TextureMapping* mapping() const;
  double handleSize(const render::Camera& cam, const Vec3& at, std::uint32_t ph) const;
  Document& doc_;
  std::vector<ObjectId> ids_;
  int channel_ = 1;
  int hover_ = -1, drag_ = -1, view_ = -1;   // 0-2 move, 3-5 turn, 6-11 sides, 12 centre
  TextureMapping start_;
  double at0_ = 0;
  Vec3 from_;
};

class UvEditor {
 public:
  struct Host {
    std::function<void(const std::string&)> print, run;
  };
  UvEditor(Document& doc, render::Gpu& gpu, Host host) : doc_(doc), gpu_(gpu), host_(std::move(host)) {}
  ~UvEditor();
  void open(ObjectId id, int channel) { id_ = id, channel_ = channel, open_ = front_ = fit_ = true, picked_.clear(), dots_.clear(), pins_.clear(); }
  bool isOpen() const { return open_; }
  void draw();

 private:
  void store(std::shared_ptr<const UvLayout> l);
  void change(const std::function<void(UvLayout&)>& f, const std::set<int>& islands = {});
  void transform(const std::function<void(float&, float&)>& f);   // the picked islands, or all
  void backdrop(const MaterialPtr& m, float& tw, float& th);
  void outline(const std::string& path) const;
  Document& doc_;
  render::Gpu& gpu_;
  Host host_;
  ObjectId id_ = kNoObject;
  int channel_ = 1;
  bool open_ = false, front_ = false, fit_ = false;
  std::set<int> picked_;
  // Single points: their numbers in points_, which is worked out again when the layout is another.
  std::set<int> dots_, pins_;
  unwrap::Points points_, startPoints_;
  std::shared_ptr<const UvLayout> pointsOf_;
  const unwrap::Points& pointsNow(const std::shared_ptr<const UvLayout>& l);
  int slot_ = 0;                    // whose texture lies behind
  float exact_[4] = {0, 0, 0, 100};  // move u, v, turn, size as typed
  ImVec2 pan_{0, 0};
  float zoom_ = 300;                // pixels for one unit
  int mode_ = 0;                    // 0 move, 1 turn, 2 size, 3 single points
  int drag_ = 0;                    // 1 dragging pieces, 2 a pick rectangle, 3 dragging points
  ImVec2 from_{0, 0};
  std::shared_ptr<const UvLayout> start_;
  double shownStretch_ = 1, shownCover_ = 0;
  std::shared_ptr<const UvLayout> measured_;
  bool showPicture_ = true;
  MaterialPtr backMaterial_;
  int backSlot_ = 0;
  WGPUTexture backTex_ = nullptr;
  WGPUTextureView backView_ = nullptr;
  std::vector<WGPUTextureView> old_;
  float backW_ = 1, backH_ = 1;
};

}  // namespace ak::app
