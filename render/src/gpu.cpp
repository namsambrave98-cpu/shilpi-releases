#include <akriti/render/gpu.hpp>
#include <akriti/trace.hpp>

#include <wgpu.h>

#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace ak::render {

std::string str(WGPUStringView v) {
  if (!v.data) return {};
  if (v.length == WGPU_STRLEN) return std::string(v.data);
  return std::string(v.data, v.length);
}

// Which graphics APIs to try. Windows prefers Direct3D 12 (the most mature driver
// path on Windows, Snapdragon included); AKRITI_GRAPHICS=vulkan|dx12|gl|all overrides.
static WGPUInstanceBackend preferredBackends(bool fallback) {
  if (const char* e = std::getenv("AKRITI_GRAPHICS")) {
    std::string v = e;
    if (v == "vulkan") return WGPUInstanceBackend_Vulkan;
    if (v == "dx12" || v == "d3d12") return WGPUInstanceBackend_DX12;
    if (v == "gl" || v == "opengl") return WGPUInstanceBackend_GL;
    return WGPUInstanceBackend_All;
  }
#if defined(_WIN32)
  if (!fallback) return WGPUInstanceBackend_DX12;
#endif
  (void)fallback;
  return WGPUInstanceBackend_All;
}

WGPUInstance Gpu::createInstance(bool fallback) {
  WGPUInstanceDescriptor d = WGPU_INSTANCE_DESCRIPTOR_INIT;
  WGPUInstanceExtras extras{};
  extras.chain.sType = (WGPUSType)WGPUSType_InstanceExtras;
  extras.backends = preferredBackends(fallback);
  d.nextInChain = &extras.chain;
  WGPUInstance inst = wgpuCreateInstance(&d);
  if (!inst) throw std::runtime_error("WebGPU is not available on this computer");
  return inst;
}

Gpu::Gpu(WGPUInstance instance, WGPUSurface surface) {
  if (std::getenv("AKRITI_WGPU_LOG")) {
    wgpuSetLogLevel(WGPULogLevel_Warn);
    wgpuSetLogCallback([](WGPULogLevel, WGPUStringView m, void*) { std::fprintf(stderr, "[wgpu] %s\n", str(m).c_str()); },
                       nullptr);
  }
  instance_ = instance;
  if (!instance_) {
    instance_ = createInstance();
    ownsInstance_ = true;
  }

  WGPURequestAdapterOptions ao = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
  ao.compatibleSurface = surface;
  ao.powerPreference = WGPUPowerPreference_HighPerformance;
  struct AdapterResult {
    WGPUAdapter a = nullptr;
    std::string msg;
    bool done = false;
  } ar;
  WGPURequestAdapterCallbackInfo acb = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
  acb.mode = WGPUCallbackMode_AllowSpontaneous;
  acb.callback = [](WGPURequestAdapterStatus status, WGPUAdapter a, WGPUStringView msg, void* u1, void*) {
    auto* r = static_cast<AdapterResult*>(u1);
    if (status == WGPURequestAdapterStatus_Success) r->a = a;
    r->msg = str(msg);
    r->done = true;
  };
  acb.userdata1 = &ar;
  wgpuInstanceRequestAdapter(instance_, &ao, acb);
  for (int i = 0; !ar.done && i < 10000; ++i) wgpuInstanceProcessEvents(instance_);
  if (!ar.a && ownsInstance_ && !surface) {
    // No adapter with the preferred API (headless use): try every API.
    wgpuInstanceRelease(instance_);
    instance_ = createInstance(true);
    ar = {};
    wgpuInstanceRequestAdapter(instance_, &ao, acb);
    for (int i = 0; !ar.done && i < 10000; ++i) wgpuInstanceProcessEvents(instance_);
  }
  if (!ar.a) throw std::runtime_error("no graphics adapter found: " + ar.msg);
  adapter_ = ar.a;

  WGPUAdapterInfo ai = WGPU_ADAPTER_INFO_INIT;
  wgpuAdapterGetInfo(adapter_, &ai);
  info_.adapter = str(ai.device);
  switch (ai.backendType) {
    case WGPUBackendType_D3D12: info_.backend = "Direct3D 12"; break;
    case WGPUBackendType_Metal: info_.backend = "Metal"; break;
    case WGPUBackendType_Vulkan: info_.backend = "Vulkan"; break;
    case WGPUBackendType_OpenGL: info_.backend = "OpenGL"; break;
    default: info_.backend = "other"; break;
  }
  switch (ai.adapterType) {
    case WGPUAdapterType_DiscreteGPU: info_.type = "discrete"; break;
    case WGPUAdapterType_IntegratedGPU: info_.type = "integrated"; info_.unifiedMemory = true; break;
    case WGPUAdapterType_CPU: info_.type = "cpu"; info_.unifiedMemory = true; break;
    default: info_.type = "unknown"; break;
  }
  if (ai.backendType == WGPUBackendType_Metal) info_.unifiedMemory = true;
  wgpuAdapterInfoFreeMembers(ai);

  WGPUDeviceDescriptor dd = WGPU_DEVICE_DESCRIPTOR_INIT;
  dd.label = sv(AK_APP_NAME " device");
  dd.uncapturedErrorCallbackInfo.callback = [](WGPUDevice const*, WGPUErrorType type, WGPUStringView msg, void* u1, void*) {
    auto* self = static_cast<Gpu*>(u1);
    self->lastError_ = str(msg);
    if (self->errors_++ < 40) trace::note("graphics error: " + self->lastError_.substr(0, 700));
    std::fprintf(stderr, "[gpu error %d] %s\n", int(type), self->lastError_.c_str());
  };
  dd.uncapturedErrorCallbackInfo.userdata1 = this;
  dd.deviceLostCallbackInfo.mode = WGPUCallbackMode_AllowSpontaneous;
  dd.deviceLostCallbackInfo.callback = [](WGPUDevice const*, WGPUDeviceLostReason reason, WGPUStringView msg, void* u1, void*) {
    if (reason == WGPUDeviceLostReason_Destroyed) return;   // by us
    static_cast<Gpu*>(u1)->lost_ = true;
    trace::note("the graphics are gone: " + str(msg));
  };
  dd.deviceLostCallbackInfo.userdata1 = this;
  struct DeviceResult {
    WGPUDevice d = nullptr;
    std::string msg;
    bool done = false;
  } dr;
  WGPURequestDeviceCallbackInfo dcb = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  dcb.mode = WGPUCallbackMode_AllowSpontaneous;
  dcb.callback = [](WGPURequestDeviceStatus status, WGPUDevice d, WGPUStringView msg, void* u1, void*) {
    auto* r = static_cast<DeviceResult*>(u1);
    if (status == WGPURequestDeviceStatus_Success) r->d = d;
    r->msg = str(msg);
    r->done = true;
  };
  dcb.userdata1 = &dr;
  // A mesh of a few million triangles needs one buffer bigger than the usual 256 MB: ask for as much as
  // the graphics can give.
  WGPULimits have = WGPU_LIMITS_INIT, need = WGPU_LIMITS_INIT;
  if (wgpuAdapterGetLimits(adapter_, &have) == WGPUStatus_Success) {
    need.maxBufferSize = have.maxBufferSize;
    dd.requiredLimits = &need;
  }
  wgpuAdapterRequestDevice(adapter_, &dd, dcb);
  for (int i = 0; !dr.done && i < 10000; ++i) wgpuInstanceProcessEvents(instance_);
  if (!dr.d) {
    // Old or simple graphics may offer less than the usual limits: take what there is.
    WGPULimits limits = WGPU_LIMITS_INIT;
    if (wgpuAdapterGetLimits(adapter_, &limits) == WGPUStatus_Success) {
      dr = {};
      dd.requiredLimits = &limits;
      wgpuAdapterRequestDevice(adapter_, &dd, dcb);
      for (int i = 0; !dr.done && i < 10000; ++i) wgpuInstanceProcessEvents(instance_);
    }
  }
  if (!dr.d) throw std::runtime_error("could not open the graphics device: " + dr.msg);
  device_ = dr.d;
  queue_ = wgpuDeviceGetQueue(device_);
}

Gpu::~Gpu() {
  if (queue_) wgpuQueueRelease(queue_);
  if (device_) wgpuDeviceRelease(device_);
  if (adapter_) wgpuAdapterRelease(adapter_);
  if (ownsInstance_ && instance_) wgpuInstanceRelease(instance_);
}

bool Gpu::submit(WGPUCommandEncoder encoder) {
  const unsigned before = errors_;
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(encoder, nullptr);
  wgpuCommandEncoderRelease(encoder);
  const bool good = cb && errors_ == before && !lost_;
  if (good) wgpuQueueSubmit(queue_, 1, &cb);
  if (cb) wgpuCommandBufferRelease(cb);
  return good;
}

void Gpu::waitIdle() { wgpuDevicePoll(device_, true, nullptr); }

WGPUShaderModule Gpu::shader(const char* wgsl, const char* label) {
  WGPUShaderSourceWGSL src = WGPU_SHADER_SOURCE_WGSL_INIT;
  src.code = sv(wgsl);
  WGPUShaderModuleDescriptor d = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  d.nextInChain = &src.chain;
  d.label = sv(label);
  return wgpuDeviceCreateShaderModule(device_, &d);
}

}  // namespace ak::render
