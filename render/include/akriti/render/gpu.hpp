// Akriti render: the WebGPU device (through wgpu-native).
//
// One code path for every platform: wgpu-native picks Direct3D 12 on Windows
// (x64 and ARM64), Metal on macOS, and Vulkan on Linux. Headless use (tests,
// snapshots, servers) needs no window; on Linux it also runs on the software
// Vulkan driver (lavapipe), so CI machines without a GPU can render.
#pragma once

#include <webgpu.h>

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

namespace ak::render {

struct GpuInfo {
  std::string adapter;   // "NVIDIA GeForce RTX 4070", "llvmpipe"
  std::string backend;   // "D3D12", "Metal", "Vulkan"
  std::string type;      // "discrete", "integrated", "cpu"
  bool unifiedMemory = false;  // integrated and Apple/ARM GPUs share memory with the CPU
  std::uint32_t vendor = 0;    // PCI vendor number: 0x10DE is NVIDIA
};

// Which graphics API draws the program. Automatic picks by platform and card; Any tries every API and is
// the last resort.
enum class Graphics { Automatic, Direct3D12, Vulkan, OpenGL, Any };

const char* graphicsKey(Graphics g);   // "auto", "d3d12", "vulkan", "opengl", "any": as kept in settings
const char* graphicsName(Graphics g);  // as a person reads it
// Also takes the words AKRITI_GRAPHICS has always taken (dx12, gl, all); anything else is Automatic.
Graphics graphicsFromKey(const std::string& s);
// Cards on which Direct3D 12 is known to show flickering bars across the window.
bool barsOnDirect3D12(std::uint32_t vendor, const std::string& adapter);
// The APIs to try for the window, in order, until one starts. `preferVulkan` is for Automatic on such a card.
std::vector<Graphics> graphicsOrder(Graphics choice, bool windows, bool preferVulkan);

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

  // Finish the encoder and send its work, then let go of it. Work with a mistake in it is left out, noted in
  // the log, and false is returned: the library would end the program if it were sent.
  bool submit(WGPUCommandEncoder encoder);
  bool lost() const { return lost_; }  // the graphics driver gave up (or was updated); nothing can be drawn any more

  // Block until all submitted GPU work is done.
  void waitIdle();
  WGPUShaderModule shader(const char* wgsl, const char* label);

  // Automatic is the platform's usual API (AKRITI_GRAPHICS overrides it); Any is for when that finds no
  // adapter. Throws when WebGPU cannot start.
  static WGPUInstance createInstance(Graphics api = Graphics::Automatic);
  // The card an API would use, asked without opening it. False when the API finds none.
  static bool probe(Graphics api, GpuInfo& out);

 private:
  WGPUInstance instance_ = nullptr;
  bool ownsInstance_ = false;
  WGPUAdapter adapter_ = nullptr;
  WGPUDevice device_ = nullptr;
  WGPUQueue queue_ = nullptr;
  GpuInfo info_;
  std::string lastError_;
  std::atomic<unsigned> errors_{0};
  std::atomic<bool> lost_{false};
};

inline WGPUStringView sv(const char* s) { return WGPUStringView{s, WGPU_STRLEN}; }
std::string str(WGPUStringView v);

}  // namespace ak::render
