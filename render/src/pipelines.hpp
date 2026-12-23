// The graphics pipelines, made once and shared by every view. Each is a small program that the
// graphics driver has to translate, which can take seconds on Windows, so each is made when it is
// first needed, and the big ones of Rendered views on a thread of their own.
#pragma once

#include <webgpu.h>

#include <condition_variable>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <utility>

namespace ak::render {

constexpr WGPUTextureFormat kColorFormat = WGPUTextureFormat_RGBA8Unorm;
constexpr WGPUTextureFormat kDepthFormat = WGPUTextureFormat_Depth32Float;
constexpr WGPUTextureFormat kIdFormat = WGPUTextureFormat_RG32Uint;

enum class Pipe { Mesh, Edge, Overlay, OverlayTop, Wide, WideHidden, Xray, Cap, MeshPick, EdgePick, Shadow, Render, Glass,
                  ManyMesh, ManyXray, ManyEdge, ManyMeshPick, ManyEdgePick };  // many small objects in one draw
constexpr int kPipeCount = 18;

class Pipelines {
 public:
  Pipelines(WGPUDevice device, WGPUBindGroupLayout material, WGPUBindGroupLayout mapping, std::uint64_t frameBytes, std::uint64_t objectBytes);
  ~Pipelines();
  Pipelines(const Pipelines&) = delete;
  Pipelines& operator=(const Pipelines&) = delete;

  WGPUBindGroupLayout frameLayout() const { return frame_; }    // group 0
  WGPUBindGroupLayout objectLayout() const { return object_; }  // group 1
  WGPUBindGroupLayout rowsLayout() const { return rows_; }      // group 1 of the ones for many objects

  WGPURenderPipeline get(Pipe p, int msaa);    // waits until it is there
  bool ready(Pipe p, int msaa);                // false: it is being made meanwhile
  void warm(int msaa);                         // make all but the long ones of Rendered views, on the thread
  bool busy();                                 // some are still being made

 private:
  using Key = std::pair<Pipe, int>;
  static Key keyOf(Pipe p, int msaa);
  WGPURenderPipeline make(Key k);
  WGPUShaderModule module(int which);         // 0: the plain views, 1: materials, 2: many objects
  void work();
  void ask(Key k);                             // with the lock held

  WGPUDevice device_;
  WGPUBindGroupLayout frame_ = nullptr, object_ = nullptr, rows_ = nullptr;
  WGPUPipelineLayout plain_ = nullptr, rendered_ = nullptr, many_ = nullptr;
  std::mutex modules_;
  WGPUShaderModule module_[3] = {nullptr, nullptr, nullptr};
  std::mutex lock_;
  std::condition_variable wake_, done_;
  std::map<Key, WGPURenderPipeline> made_;
  std::set<Key> making_;                       // by whichever thread
  std::deque<Key> queue_;
  std::thread thread_;
  bool stop_ = false;
};

}  // namespace ak::render
