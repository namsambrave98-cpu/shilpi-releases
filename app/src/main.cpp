// Akriti desktop application: window, WebGPU surface and the frame loop.
#include "app.hpp"
#include "motion.hpp"
#include "busy.hpp"
#include "crash.hpp"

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
// On a Mac this brings in Apple's headers, which have a type called Handle: the geometry
// kernel's macro of that name is set aside while they are read.
#pragma push_macro("Handle")
#undef Handle
#include <GLFW/glfw3native.h>
#pragma pop_macro("Handle")

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_impl_glfw.h>
#include <imgui_impl_wgpu.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include "pen_touch.hpp"

#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <utility>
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
    if (std::filesystem::exists(f) && io.Fonts->AddFontFromFileTTF(f, 17.0f * scale)) return;
  ImFontConfig cfg;
  cfg.SizePixels = 15.0f * scale;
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
void screenPicture(render::Gpu& gpu, app::App& a, WGPUTextureFormat format, int w, int h, app::Glass* glass) {
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc;
  td.size = {std::uint32_t(w), std::uint32_t(h), 1};
  td.format = format;
  WGPUTexture tex = wgpuDeviceCreateTexture(gpu.device(), &td);
  WGPUTextureView view = wgpuTextureCreateView(tex, nullptr);
  if (glass && a.look() != app::Look::Plain) glass->draw(ImGui::GetDrawData(), view, w, h, a.look(), a.lightGround());
  else {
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
    gpu.submit(enc);
  }
  a.takeScreen(render::readPicture(gpu, tex, w, h, format == WGPUTextureFormat_BGRA8Unorm || format == WGPUTextureFormat_BGRA8UnormSrgb), w, h);
  wgpuTextureViewRelease(view);
  wgpuTextureRelease(tex);
}

// The graphics driver stopped, or shows nothing for long while the person wants to leave. What is not saved
// is kept, and the program ends with a word instead of standing there.
static void giveUp(render::Gpu& gpu, app::App& a, GLFWwindow* window, double since) {
  static bool said = false;
  if (!said) said = true, trace::note(gpu.lost() ? "no more pictures: the graphics are gone" : "no picture could be shown for " + std::to_string(int(glfwGetTime() - since)) + " s");
  if (!gpu.lost() && !a.quitAsked()) return;
  const bool kept = a.rescue();
  trace::note(kept ? "unsaved work was kept; closing" : "nothing was unsaved; closing");
#if defined(_WIN32)
  ak::app::tellInWindow(glfwGetWin32Window(window), kept ? L"The graphics of this computer stopped, so " AK_APP_NAME " has to close.\n\nYour unsaved work was kept. Start " AK_APP_NAME " again and type Autosave Recover (RECOVER in a 2D drawing)."
                                               : L"The graphics of this computer stopped, so " AK_APP_NAME " has to close. Everything was saved.\n\nPlease start it again.");
#endif
  (void)window;
  ak::leave(gpu.lost() ? 1 : 0);
}

// Ctrl+S pressed and let go quickly while one picture takes long: Ctrl's release would be seen together with the
// press of S, and the key taken for a plain S. The release, and what came after it, waits for the next picture.
struct KeepModifiers {
  KeepModifiers() {
    auto& q = ImGui::GetCurrentContext()->InputEventsQueue;
    bool pressed = false;
    for (int i = 0; i < q.Size; ++i) {
      const ImGuiInputEvent& e = q[i];
      const bool key = e.Type == ImGuiInputEventType_Key;
      const bool modifier = key && ((e.Key.Key & ImGuiMod_Mask_) != 0 || (e.Key.Key >= ImGuiKey_LeftCtrl && e.Key.Key <= ImGuiKey_RightSuper));
      if ((key && !modifier && e.Key.Down) || (e.Type == ImGuiInputEventType_MouseButton && e.MouseButton.Down)) pressed = true;
      if (!pressed || !modifier || e.Key.Down) continue;
      for (int k = i; k < q.Size; ++k) held.push_back(q[k]);
      q.resize(i);
      break;
    }
  }
  ~KeepModifiers() {
    for (const auto& e : held) ImGui::GetCurrentContext()->InputEventsQueue.push_back(e);
  }
  std::vector<ImGuiInputEvent> held;
};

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
  GLFWwindow* window = glfwCreateWindow(winW, winH, AK_APP_NAME, nullptr, nullptr);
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
  {
    const auto kept = ak::app::loadModelSettings();
    if (auto i = kept.find("ui.size"); i != kept.end()) uiScale *= std::clamp(float(std::atof(i->second.c_str())) / 100, 0.7f, 2.f);
  }
  if (const char* env = std::getenv("AKRITI_UI_SCALE")) uiScale = float(std::atof(env));

  // The graphics: what was chosen in Options > View, else the usual API of the system, except on a card
  // where that one is known to flicker. Each is tried in turn until one starts. AKRITI_GRAPHICS overrides.
  using render::Graphics;
  const bool forced = std::getenv("AKRITI_GRAPHICS") != nullptr;
  const Graphics chosen = forced ? Graphics::Automatic : render::graphicsFromKey(app::loadGraphicsKey());
#if defined(_WIN32)
  constexpr bool onWindows = true;
#else
  constexpr bool onWindows = false;
#endif
  bool flickers = false;
  if (onWindows && !forced && chosen == Graphics::Automatic) {
    try {
      render::GpuInfo card;
      flickers = render::Gpu::probe(Graphics::Direct3D12, card) && render::barsOnDirect3D12(card.vendor, card.adapter);
    } catch (const std::exception& e) {
      trace::note(std::string("could not ask which card: ") + e.what());
    }
  }
  const std::vector<Graphics> order =
      forced ? std::vector<Graphics>{Graphics::Automatic, Graphics::Any} : render::graphicsOrder(chosen, onWindows, flickers);

  SurfaceState ss;
  std::unique_ptr<render::Gpu> gpu;
  Graphics used = Graphics::Automatic;
  std::string whyNot, passedOver;
  for (const Graphics api : order) {
    const bool risky = api == Graphics::Vulkan || api == Graphics::OpenGL;
    const std::string key = render::graphicsKey(api);
    if (risky && app::graphicsStartFailed(key)) {
      passedOver = render::graphicsName(api);
      trace::note(passedOver + " is passed over: the last start with it did not finish");
      continue;
    }
    if (risky) app::noteGraphicsStarting(key);
    WGPUInstance instance = nullptr;
    try {
      instance = render::Gpu::createInstance(api);
      ss.surface = createSurface(instance, window);
      if (!ss.surface) throw std::runtime_error("no surface for the window");
      gpu = std::make_unique<render::Gpu>(instance, ss.surface);
      WGPUSurfaceCapabilities can = WGPU_SURFACE_CAPABILITIES_INIT;
      wgpuSurfaceGetCapabilities(ss.surface, gpu->adapter(), &can);
      const bool shows = can.formatCount > 0;
      wgpuSurfaceCapabilitiesFreeMembers(can);
      if (!shows) throw std::runtime_error("it cannot draw in the window");
      used = api;
      break;
    } catch (const std::exception& e) {
      whyNot += std::string(whyNot.empty() ? "" : "; ") + render::graphicsName(api) + ": " + e.what();
      trace::note(std::string(render::graphicsName(api)) + " did not start: " + e.what());
      gpu.reset();
      if (ss.surface) wgpuSurfaceRelease(ss.surface), ss.surface = nullptr;
      if (instance) wgpuInstanceRelease(instance);
      if (risky) app::noteGraphicsStarted();
    }
  }
  if (!gpu) {
    std::fprintf(stderr, "Graphics start-up failed: %s\n", whyNot.c_str());
    return 1;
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
#if defined(_WIN32)
  ak::app::penAndTouch(glfwGetWin32Window(window));
#endif
  ImGui_ImplWGPU_InitInfo ii;
  ii.Device = gpu->device();
  ii.NumFramesInFlight = 3;
  ii.RenderTargetFormat = ss.format;
  ImGui_ImplWGPU_Init(&ii);

  step = std::make_unique<trace::Step>("setting up the program");
  app::App application(*gpu, window);
  step.reset();
  // A fault keeps a copy of unsaved work; heavy work runs beside the window and takes Esc.
  app::installCrashGuard([&application] { application.rescue(" (at a fault)"); });
  static bool closeLater = false;  // asked for while busy; taken up between two pictures
  app::installBusy({window, [&application] { return application.sketching(); },
                    [&application](const std::string& what) { application.forceStop(what); },
                    [&application] { return application.title(); }, [] { closeLater = true; }});
  ak::work::setBehind([&application](const std::string& what, std::function<std::string()> fn) { return application.takeBeside(what, std::move(fn)); });
  for (int i = 1; i < argc; ++i)
    if (std::strcmp(argv[i], "--recover") == 0) application.recover();
    else application.openFile(argv[i]);
  if (!std::getenv("AKRITI_SCREENSHOT_FRAMES")) application.updates().checkAtStart();

  // Files dropped on the window are opened (or imported).
  glfwSetWindowUserPointer(window, &application);
  // Opened from the loop, not from inside the callback: opening may go on handling the window's events.
  static std::vector<std::string> dropped;
  glfwSetDropCallback(window, [](GLFWwindow*, int n, const char** paths) { dropped.insert(dropped.end(), paths, paths + n); });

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
  std::unique_ptr<app::Glass> glass;
  std::unique_ptr<app::motion::Crossing> crossing;
  int screenShown = -1;
  bool turned = false;
  std::string lastTitle;
  bool warmed = false;
  double failingSince = -1;  // since when no picture could be shown

  while (!glfwWindowShouldClose(window) && !application.quitRequested()) {
    if (application.resting()) glfwWaitEventsTimeout(0.25);
    else glfwPollEvents();
    for (const auto& path : std::exchange(dropped, {})) application.openFile(path);
    if (std::exchange(closeLater, false)) application.requestQuit();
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
      failingSince = -1;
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
      if (failingSince < 0) failingSince = glfwGetTime();
      if (gpu->lost() || glfwGetTime() - failingSince > 3) giveUp(*gpu, application, window, failingSince);
      std::this_thread::sleep_for(std::chrono::milliseconds(15));
      configure(*gpu, ss, fbw, fbh);
      continue;
    }
    glfwPollEvents();
    // The window may have got another size while we waited: a picture of the new size does not fit on the old one.
    int nowW = 0, nowH = 0;
    glfwGetFramebufferSize(window, &nowW, &nowH);
    if (nowW != fbw || nowH != fbh) {
      wgpuTextureRelease(st.texture);
      continue;
    }

    std::unique_ptr<trace::Step> drawing;
    if (frameNo < 5) drawing = std::make_unique<trace::Step>("drawing frame " + std::to_string(frameNo + 1));
    const double began = trace::Timer::now();
    ImGui_ImplWGPU_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    {
      const KeepModifiers keep;   // Ctrl let go in the same picture as its letter was pressed
      ImGui::NewFrame();
    }
    application.frame();
    ImGui::Render();
    if (trace::Timer::on()) trace::Timer::took("the program", trace::Timer::now() - began);
    if (drawing) drawing = nullptr, drawing = std::make_unique<trace::Step>("showing frame " + std::to_string(frameNo + 1));

    std::string t = application.title();
#ifdef AKRITI_TEST_LABEL
    if (*AKRITI_TEST_LABEL) t += std::string(" [") + AKRITI_TEST_LABEL + "]";
#endif
    if (t != lastTitle) {
      glfwSetWindowTitle(window, t.c_str());
      lastTitle = t;
    }

    WGPUTextureView view = wgpuTextureCreateView(st.texture, nullptr);
    const auto picture = [&](WGPUTextureView to) {
      if (application.look() != app::Look::Plain) {
        if (!glass) glass = std::make_unique<app::Glass>(*gpu, ss.format);
        glass->draw(ImGui::GetDrawData(), to, fbw, fbh, application.look(), application.lightGround());
      } else {
        WGPURenderPassColorAttachment ca = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        ca.view = to;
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
        gpu->submit(enc);
      }
    };
    picture(view);
    // The screen that is left fades over the next one. Its picture is that of the frame in which it was changed, or
    // the last one of the turn from the drawing to the model and back.
    {
      const bool moves = app::motion::on(), changed = application.screen() != screenShown;
      bool fresh = false;                                // kept in this very frame, which still shows the old screen
      if (moves && !crossing) crossing = std::make_unique<app::motion::Crossing>(*gpu, ss.format);
      if (moves && screenShown >= 0 && (changed || (application.turning() && !crossing->active()))) {
        fresh = !(changed && turned);
        if (fresh) picture(crossing->begin(fbw, fbh));
        if (changed) crossing->started();
      }
      turned = application.turning();
      screenShown = application.screen();
      if (crossing && !fresh) crossing->draw(view);
    }
    if (application.wantsScreen()) screenPicture(*gpu, application, ss.format, fbw, fbh, glass.get());
    wgpuSurfacePresent(ss.surface);
    failingSince = -1;
    if (gpu->lost()) giveUp(*gpu, application, window, 0);
    wgpuTextureViewRelease(view);
    wgpuTextureRelease(st.texture);
    if (trace::Timer::on()) trace::Timer::took("in all", trace::Timer::now() - began), trace::Timer::picture();
    ++frameNo;
    if (frameNo <= 5) trace::note("frame " + std::to_string(frameNo) + " is on the screen, " + std::to_string(fbw) + " x " + std::to_string(fbh));
    if (frameNo == 3) application.warmUp();
    if (frameNo == 5) app::noteGraphicsStarted();
    if (shotFrames && frameNo >= shotFrames) break;
  }

  // Gone at once. The system takes back windows, memory and graphics by itself; tidying them up here means
  // waiting for shaders under way, sockets and drivers, and the window would stand there not answering.
  glfwHideWindow(window);
  application.goodbye();
  application.updates().launchIfArmed();
  trace::note("closed");
  ak::leave(0);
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
