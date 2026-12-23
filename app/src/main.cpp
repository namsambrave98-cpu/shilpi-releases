// Akriti desktop application: window, WebGPU surface and the frame loop.
#include "app.hpp"

#include <akriti/leave.hpp>
#include <akriti/trace.hpp>
#include "settings.hpp"
#include <akriti/render/gpu.hpp>
#include <akriti/version.hpp>

#if defined(_WIN32)
#define GLFW_EXPOSE_NATIVE_WIN32
#elif defined(__APPLE__)
#define GLFW_EXPOSE_NATIVE_COCOA
#else
#define GLFW_EXPOSE_NATIVE_X11
#define GLFW_EXPOSE_NATIVE_WAYLAND
#endif
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <imgui.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_wgpu.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

using namespace ak;

namespace {

WGPUSurface createSurface(WGPUInstance instance, GLFWwindow* w) {
  ImGui_ImplWGPU_CreateSurfaceInfo info{};
  info.Instance = instance;
#if defined(_WIN32)
  info.System = "win32";
  info.RawWindow = glfwGetWin32Window(w);
  info.RawInstance = ::GetModuleHandle(nullptr);
#elif defined(__APPLE__)
  info.System = "cocoa";
  info.RawWindow = glfwGetCocoaWindow(w);
#else
  if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) {
    info.System = "wayland";
    info.RawDisplay = glfwGetWaylandDisplay();
    info.RawSurface = glfwGetWaylandWindow(w);
  } else {
    info.System = "x11";
    info.RawDisplay = glfwGetX11Display();
    info.RawWindow = reinterpret_cast<void*>(glfwGetX11Window(w));
  }
#endif
  return ImGui_ImplWGPU_CreateWGPUSurfaceHelper(&info);
}

struct SurfaceState {
  WGPUSurface surface = nullptr;
  WGPUTextureFormat format = WGPUTextureFormat_BGRA8Unorm;
  int width = 0, height = 0;
};

void configure(render::Gpu& gpu, SurfaceState& s, int w, int h) {
  WGPUSurfaceConfiguration c = WGPU_SURFACE_CONFIGURATION_INIT;
  c.device = gpu.device();
  c.format = s.format;
  c.usage = WGPUTextureUsage_RenderAttachment;
  c.width = std::uint32_t(w);
  c.height = std::uint32_t(h);
  c.presentMode = WGPUPresentMode_Fifo;
  c.alphaMode = WGPUCompositeAlphaMode_Auto;
  // What is seen follows the hand closely: at most one picture waits to be shown.
  WGPUSurfaceConfigurationExtras extras{};
  extras.chain.sType = WGPUSType(WGPUSType_SurfaceConfigurationExtras);
  extras.desiredMaximumFrameLatency = 1;
  c.nextInChain = &extras.chain;
  wgpuSurfaceConfigure(s.surface, &c);
  s.width = w;
  s.height = h;
}

// Use the operating system's UI font when there is one; ImGui's built-in font otherwise.
void loadFonts(float scale) {
  ImGuiIO& io = ImGui::GetIO();
  const char* candidates[] = {
#if defined(_WIN32)
      "C:\\Windows\\Fonts\\segoeui.ttf",
#elif defined(__APPLE__)
      "/System/Library/Fonts/SFNS.ttf", "/System/Library/Fonts/Helvetica.ttc",
#else
      "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "/usr/share/fonts/TTF/DejaVuSans.ttf",
      "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
#endif
  };
  for (auto* f : candidates)
    if (std::filesystem::exists(f) && io.Fonts->AddFontFromFileTTF(f, 15.0f * scale)) return;
  ImFontConfig cfg;
  cfg.SizePixels = 13.0f * scale;
  io.Fonts->AddFontDefault(&cfg);
}

void applyStyle(float scale) {
  ImGui::StyleColorsDark();
  ImGuiStyle& s = ImGui::GetStyle();
  s.WindowRounding = 0;
  s.FrameRounding = 4;
  s.GrabRounding = 4;
  s.TabRounding = 4;
  s.FramePadding = {7, 4};
  s.ItemSpacing = {6, 5};
  s.WindowBorderSize = 0;
  ImVec4* c = s.Colors;
  c[ImGuiCol_WindowBg] = {0.17f, 0.18f, 0.19f, 1};
  c[ImGuiCol_ChildBg] = {0.15f, 0.16f, 0.17f, 1};
  c[ImGuiCol_MenuBarBg] = {0.14f, 0.15f, 0.16f, 1};
  c[ImGuiCol_Button] = {0.27f, 0.28f, 0.30f, 1};
  c[ImGuiCol_ButtonHovered] = {0.84f, 0.50f, 0.18f, 0.75f};
  c[ImGuiCol_ButtonActive] = {0.84f, 0.50f, 0.18f, 1};
  c[ImGuiCol_Header] = {0.84f, 0.50f, 0.18f, 0.45f};
  c[ImGuiCol_HeaderHovered] = {0.84f, 0.50f, 0.18f, 0.65f};
  c[ImGuiCol_Tab] = {0.22f, 0.23f, 0.25f, 1};
  c[ImGuiCol_TabSelected] = {0.84f, 0.50f, 0.18f, 0.8f};
  c[ImGuiCol_TabHovered] = {0.84f, 0.50f, 0.18f, 0.6f};
  c[ImGuiCol_FrameBg] = {0.24f, 0.25f, 0.27f, 1};
  c[ImGuiCol_CheckMark] = {0.95f, 0.65f, 0.30f, 1};
  s.ScaleAllSizes(scale);
}

}  // namespace

// ScreenCaptureToFile and ScreenCaptureToClipboard: the same frame once more, into a picture.
void screenPicture(render::Gpu& gpu, app::App& a, WGPUTextureFormat format, int w, int h) {
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
  td.size = {std::uint32_t(w), std::uint32_t(h), 1};
  td.format = format;
  WGPUTexture tex = wgpuDeviceCreateTexture(gpu.device(), &td);
  WGPUTextureView view = wgpuTextureCreateView(tex, nullptr);
  WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  ca.view = view;
  ca.loadOp = WGPULoadOp_Clear;
  ca.storeOp = WGPUStoreOp_Store;
  ca.clearValue = {0.12, 0.12, 0.13, 1};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1;
  rp.colorAttachments = &ca;
  WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu.device(), nullptr);
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
  ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass);
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
  wgpuQueueSubmit(gpu.queue(), 1, &cb);
  wgpuCommandBufferRelease(cb);
  wgpuCommandEncoderRelease(enc);
  a.takeScreen(render::readPicture(gpu, tex, w, h, format == WGPUTextureFormat_BGRA8Unorm || format == WGPUTextureFormat_BGRA8UnormSrgb), w, h);
  wgpuTextureViewRelease(view);
  wgpuTextureRelease(tex);
}

static int run(int argc, char** argv) {
  trace::open(app::settingsFolder() / "startup-log.txt");
  trace::note(buildInfo());
  auto step = std::make_unique<trace::Step>("opening the window");
  glfwSetErrorCallback([](int code, const char* msg) { std::fprintf(stderr, "GLFW error %d: %s\n", code, msg); });
  if (!glfwInit()) {
    std::fprintf(stderr, "Could not start the window system.\n");
    return 1;
  }
  glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
  glfwWindowHint(GLFW_MAXIMIZED, GLFW_TRUE);  // the whole screen, as CAD programs open
  // Restored, it is most of the screen, whatever its scale.
  int winW = 1600, winH = 960;
  if (auto* mon = glfwGetPrimaryMonitor()) {
    int mx, my, mw = 0, mh = 0;
    glfwGetMonitorWorkarea(mon, &mx, &my, &mw, &mh);
    float ms = 1, msy = 1;
#if !defined(__APPLE__)
    glfwGetMonitorContentScale(mon, &ms, &msy);
#endif
    if (mw > 0 && mh > 0) winW = std::min(int(1600 * ms), mw * 9 / 10), winH = std::min(int(960 * ms), mh * 9 / 10);
    if (mw <= 1600 || mh <= 960) winW = std::min(mw, 1600), winH = std::min(mh, 960);
  }
  GLFWwindow* window = glfwCreateWindow(winW, winH, "Akriti", nullptr, nullptr);
  if (!window) {
    std::fprintf(stderr, "Could not open a window.\n");
    return 1;
  }
  float xs = 1, ys = 1;
  glfwGetWindowContentScale(window, &xs, &ys);
  // On macOS the framebuffer is already scaled; elsewhere scale the UI by the monitor's DPI.
#if defined(__APPLE__)
  float uiScale = 1.0f;
#else
  float uiScale = std::max(1.0f, xs);
#endif
  if (const char* env = std::getenv("AKRITI_UI_SCALE")) uiScale = float(std::atof(env));

  WGPUInstance instance = render::Gpu::createInstance();
  SurfaceState ss;
  ss.surface = createSurface(instance, window);
  if (!ss.surface) {
    std::fprintf(stderr, "Could not create a WebGPU surface for the window.\n");
    return 1;
  }
  std::unique_ptr<render::Gpu> gpu;
  try {
    gpu = std::make_unique<render::Gpu>(instance, ss.surface);
  } catch (const std::exception& first) {
    // The preferred API (Direct3D 12 on Windows) found nothing: try every API.
    wgpuSurfaceRelease(ss.surface);
    wgpuInstanceRelease(instance);
    instance = render::Gpu::createInstance(true);
    ss.surface = createSurface(instance, window);
    try {
      if (!ss.surface) throw std::runtime_error("no surface");
      gpu = std::make_unique<render::Gpu>(instance, ss.surface);
    } catch (const std::exception& e) {
      std::fprintf(stderr, "Graphics start-up failed: %s (%s)\n", e.what(), first.what());
      return 1;
    }
  }
  trace::note("graphics: " + gpu->info().adapter + ", " + gpu->info().backend + ", screen scale " + std::to_string(uiScale));
  step = std::make_unique<trace::Step>("fonts");
  WGPUSurfaceCapabilities caps = WGPU_SURFACE_CAPABILITIES_INIT;
  wgpuSurfaceGetCapabilities(ss.surface, gpu->adapter(), &caps);
  if (caps.formatCount > 0) {
    ss.format = caps.formats[0];
    // Prefer a non-sRGB 8-bit format so ImGui colours look as designed.
    for (std::size_t i = 0; i < caps.formatCount; ++i)
      if (caps.formats[i] == WGPUTextureFormat_BGRA8Unorm || caps.formats[i] == WGPUTextureFormat_RGBA8Unorm) {
        ss.format = caps.formats[i];
        break;
      }
  }
  wgpuSurfaceCapabilitiesFreeMembers(caps);
  int fbw, fbh;
  glfwGetFramebufferSize(window, &fbw, &fbh);
  configure(*gpu, ss, fbw, fbh);

  IMGUI_CHECKVERSION();
  ImGui::CreateContext();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
  io.IniFilename = nullptr;
  applyStyle(uiScale);
  loadFonts(uiScale);
  ImGui_ImplGlfw_InitForOther(window, true);
  ImGui_ImplWGPU_InitInfo ii;
  ii.Device = gpu->device();
  ii.NumFramesInFlight = 3;
  ii.RenderTargetFormat = ss.format;
  ImGui_ImplWGPU_Init(&ii);

  step = std::make_unique<trace::Step>("setting up the program");
  app::App application(*gpu, window);
  step.reset();
  for (int i = 1; i < argc; ++i) application.openFile(argv[i]);

  // Files dropped on the window are opened (or imported).
  glfwSetWindowUserPointer(window, &application);
  glfwSetDropCallback(window, [](GLFWwindow* w, int n, const char** paths) {
    auto* a = static_cast<app::App*>(glfwGetWindowUserPointer(w));
    for (int i = 0; i < n; ++i) a->openFile(paths[i]);
  });

  // The window's close button asks about unsaved work, also from the taskbar while minimised.
  glfwSetWindowCloseCallback(window, [](GLFWwindow* w) {
    glfwSetWindowShouldClose(w, GLFW_FALSE);
    if (glfwGetWindowAttrib(w, GLFW_ICONIFIED)) glfwRestoreWindow(w);
    static_cast<app::App*>(glfwGetWindowUserPointer(w))->requestQuit();
  });

  // Optional: save a screenshot after N frames and exit (used for automated UI checks).
  int shotFrames = std::getenv("AKRITI_SCREENSHOT_FRAMES") ? std::atoi(std::getenv("AKRITI_SCREENSHOT_FRAMES")) : 0;
  const char* shotScript = std::getenv("AKRITI_STARTUP_COMMANDS");
  int frameNo = 0;
  std::string lastTitle;
  bool warmed = false;

  while (!glfwWindowShouldClose(window) && !application.quitRequested()) {
    if (application.resting()) glfwWaitEventsTimeout(0.25);
    else glfwPollEvents();
    trace::beat(application.lastCommand());
    application.pumpAi();
    static double lastFrame = 0, longest = 0;
    if (!warmed && frameNo > 3) {
      longest = std::max(longest, glfwGetTime() - lastFrame);
      if (!application.warming()) warmed = true, trace::note("all shaders are ready; the longest wait for a picture meanwhile was " + std::to_string(int(longest * 1000)) + " ms");
    }
    lastFrame = glfwGetTime();
    if (glfwGetWindowAttrib(window, GLFW_ICONIFIED)) {
      glfwWaitEventsTimeout(0.1);
      continue;
    }
    glfwGetFramebufferSize(window, &fbw, &fbh);
    if (fbw <= 0 || fbh <= 0) continue;
    if (fbw != ss.width || fbh != ss.height) configure(*gpu, ss, fbw, fbh);

    // Commands given in AKRITI_STARTUP_COMMANDS (';'-separated) run once the window is up.
    if (shotScript && frameNo == 2) application.runCommands(shotScript);

    // The screen's turn is waited for first and the mouse asked last, so the picture shows where the
    // hand is now and not where it was a picture ago.
    WGPUSurfaceTexture st = WGPU_SURFACE_TEXTURE_INIT;
    wgpuSurfaceGetCurrentTexture(ss.surface, &st);
    if (st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessOptimal &&
        st.status != WGPUSurfaceGetCurrentTextureStatus_SuccessSuboptimal) {
      if (st.texture) wgpuTextureRelease(st.texture);
      configure(*gpu, ss, fbw, fbh);
      continue;
    }
    glfwPollEvents();

    std::unique_ptr<trace::Step> drawing;
    if (frameNo < 5) drawing = std::make_unique<trace::Step>("drawing frame " + std::to_string(frameNo + 1));
    const double began = trace::Timer::now();
    ImGui_ImplWGPU_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    application.frame();
    ImGui::Render();
    if (trace::Timer::on()) trace::Timer::took("the program", trace::Timer::now() - began);
    if (drawing) drawing = nullptr, drawing = std::make_unique<trace::Step>("showing frame " + std::to_string(frameNo + 1));

    std::string t = application.title();
    if (t != lastTitle) {
      glfwSetWindowTitle(window, t.c_str());
      lastTitle = t;
    }

    WGPUTextureView view = wgpuTextureCreateView(st.texture, nullptr);
    WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    ca.view = view;
    ca.loadOp = WGPULoadOp_Clear;
    ca.storeOp = WGPUStoreOp_Store;
    ca.clearValue = {0.12, 0.12, 0.13, 1};
    WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    rp.colorAttachmentCount = 1;
    rp.colorAttachments = &ca;
    WGPUCommandEncoder enc = wgpuDeviceCreateCommandEncoder(gpu->device(), nullptr);
    WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(enc, &rp);
    ImGui_ImplWGPU_RenderDrawData(ImGui::GetDrawData(), pass);
    wgpuRenderPassEncoderEnd(pass);
    wgpuRenderPassEncoderRelease(pass);
    WGPUCommandBuffer cb = wgpuCommandEncoderFinish(enc, nullptr);
    wgpuQueueSubmit(gpu->queue(), 1, &cb);
    wgpuCommandBufferRelease(cb);
    wgpuCommandEncoderRelease(enc);
    if (application.wantsScreen()) screenPicture(*gpu, application, ss.format, fbw, fbh);
    wgpuSurfacePresent(ss.surface);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(st.texture);
    if (trace::Timer::on()) trace::Timer::took("in all", trace::Timer::now() - began), trace::Timer::picture();
    ++frameNo;
    if (frameNo <= 5) trace::note("frame " + std::to_string(frameNo) + " is on the screen, " + std::to_string(fbw) + " x " + std::to_string(fbh));
    if (frameNo == 3) application.warmUp();
    if (shotFrames && frameNo >= shotFrames) break;
  }

  ImGui_ImplWGPU_Shutdown();
  ImGui_ImplGlfw_Shutdown();
  ImGui::DestroyContext();
  wgpuSurfaceRelease(ss.surface);
  gpu.reset();
  wgpuInstanceRelease(instance);
  glfwDestroyWindow(window);
  glfwTerminate();
  return 0;
}

#if AKRITI_CLI_IN_APP
int akritiCli(int argc, char** argv);
// A program with windows has no console of its own: write to the one it was started from.
static void useConsole() {
  AttachConsole(ATTACH_PARENT_PROCESS);
  auto ours = [](DWORD which) {
    HANDLE h = GetStdHandle(which);
    return h && h != INVALID_HANDLE_VALUE && GetFileType(h) != FILE_TYPE_CHAR && GetFileType(h) != FILE_TYPE_UNKNOWN;  // a file or a pipe
  };
  if (!ours(STD_OUTPUT_HANDLE)) std::freopen("CONOUT$", "w", stdout);
  if (!ours(STD_ERROR_HANDLE)) std::freopen("CONOUT$", "w", stderr);
}
#endif

int main(int argc, char** argv) {
#if AKRITI_CLI_IN_APP
  if (argc > 1 && std::strcmp(argv[1], "--cli") == 0) {
    useConsole();
    const int code = akritiCli(argc - 1, argv + 1);
    std::cout.flush();
    std::fflush(nullptr);
    ak::leave(code);
  }
#endif
  ak::leave(run(argc, argv));
}
