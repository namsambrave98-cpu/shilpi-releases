// Akriti render: the WebGPU device (through wgpu-native).
//
// One code path for every platform: wgpu-native picks Direct3D 12 on Windows
// (x64 and ARM64), Metal on macOS, and Vulkan on Linux. Headless use (tests,
// snapshots, servers) needs no window; on Linux it also runs on the software
// Vulkan driver (lavapipe), so CI machines without a GPU can render.
#pragma once

#include <webgpu.h>

#include <string>

namespace ak::render {

struct GpuInfo {
  std::string adapter;   // "NVIDIA GeForce RTX 4070", "llvmpipe"
  std::string backend;   // "D3D12", "Metal", "Vulkan"
  std::string type;      // "discrete", "integrated", "cpu"
  bool unifiedMemory = false;  // integrated and Apple/ARM GPUs share memory with the CPU
};

class Gpu {
 public:
  // compatibleSurface may be null for headless use.
  explicit Gpu(WGPUInstance instance = nullptr, WGPUSurface compatibleSurface = nullptr);
  ~Gpu();
  Gpu(const Gpu&) = delete;
  Gpu& operator=(const Gpu&) = delete;

  WGPUInstance instance() const { return instance_; }
  WGPUAdapter adapter() const { return adapter_; }
  WGPUDevice device() const { return device_; }
  WGPUQueue queue() const { return queue_; }
  const GpuInfo& info() const { return info_; }
  std::string lastError() const { return lastError_; }

  // Block until all submitted GPU work is done.
  void waitIdle();
  WGPUShaderModule shader(const char* wgsl, const char* label);

  // fallback = true tries every graphics API (used when the preferred one finds no adapter).
  static WGPUInstance createInstance(bool fallback = false);

 private:
  WGPUInstance instance_ = nullptr;
  bool ownsInstance_ = false;
  WGPUAdapter adapter_ = nullptr;
  WGPUDevice device_ = nullptr;
  WGPUQueue queue_ = nullptr;
  GpuInfo info_;
  std::string lastError_;
};

inline WGPUStringView sv(const char* s) { return WGPUStringView{s, WGPU_STRLEN}; }
std::string str(WGPUStringView v);

}  // namespace ak::render
