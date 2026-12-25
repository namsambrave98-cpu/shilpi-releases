// Pictures made with Render: the window they appear in, parts of a view, recorded animations and
// batches of named views; the Rendering panel (lights, sun, surroundings, ground, settings); the
// lights' own view commands; and the display meshes shown over objects.
#include "app.hpp"
#include "prop_rows.hpp"
#include "file_dialog.hpp"
#include "render_tools.hpp"

#include <akriti/geometry.hpp>
#include <akriti/materials.hpp>
#include <akriti/pictures.hpp>
#include <akriti/render/offscreen.hpp>

#include <misc/cpp/imgui_stdlib.h>
#include <stb_image.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;
using lighting::Surroundings;

namespace {
constexpr double kPi = 3.14159265358979323846;
std::string low(std::string s) {
  for (auto& c : s) c = char(std::tolower((unsigned char)c));
  return s;
}
std::string count(int n, const char* one) { return std::to_string(n) + " " + one + (n == 1 ? "" : "s"); }
std::string howLong(double s) {
  char b[40];
  if (s < 60) std::snprintf(b, sizeof b, "%.1f s", s);
  else std::snprintf(b, sizeof b, "%d min %02d s", int(s) / 60, int(s) % 60);
  return b;
}
fs::path lastPicture() { return settingsFolder() / "last rendering.png"; }
}  // namespace

// ---- a picture on the screen ------------------------------------------------------------------------

void ScreenPicture::put(render::Gpu& gpu, const std::vector<std::uint8_t>& rgba, int w, int h) {
  if (w < 1 || h < 1 || rgba.size() < std::size_t(w) * h * 4) return;
  if (!tex_ || w != w_ || h != h_) {
    drop();
    WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
    td.size = {std::uint32_t(w), std::uint32_t(h), 1};
    td.format = WGPUTextureFormat_RGBA8Unorm;
    td.usage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    tex_ = wgpuDeviceCreateTexture(gpu.device(), &td);
    view_ = wgpuTextureCreateView(tex_, nullptr);
    w_ = w, h_ = h;
  }
  WGPUTexelCopyTextureInfo dst = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  dst.texture = tex_;
  WGPUTexelCopyBufferLayout lay = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
  lay.bytesPerRow = std::uint32_t(w * 4), lay.rowsPerImage = std::uint32_t(h);
  WGPUExtent3D ext{std::uint32_t(w), std::uint32_t(h), 1};
  wgpuQueueWriteTexture(gpu.queue(), &dst, rgba.data(), std::size_t(w) * h * 4, &lay, &ext);
}
// This frame may still be drawing the old one.
void ScreenPicture::drop() {
  if (view_) old_.push_back({view_, tex_, ImGui::GetFrameCount()});
  view_ = nullptr, tex_ = nullptr, w_ = h_ = 0;
}
void ScreenPicture::tidy(bool all) {
  for (auto it = old_.begin(); it != old_.end();) {
    if (!all && ImGui::GetFrameCount() - it->frame < 3) {
      ++it;
      continue;
    }
    wgpuTextureViewRelease(it->view), wgpuTextureRelease(it->tex);
    it = old_.erase(it);
  }
}
ScreenPicture::~ScreenPicture() {
  if (view_) old_.push_back({view_, tex_, 0});
  tidy(true);
}

RenderTools::~RenderTools() = default;

// ---- making pictures --------------------------------------------------------------------------------

void App::startPicture(ViewPanel& v, const PictureAsk& ask) {
  RenderTools& r = *render_;
  auto set = lighting::settings(doc_);
  const float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
  const double vw = std::max(16.f, v.size.x * dpi), vh = std::max(16.f, v.size.y * dpi);
  int w = set.width, h = set.height;
  if (w <= 0 && h <= 0) w = int(vw), h = int(vh);
  else if (w <= 0) w = int(std::lround(h * vw / vh));
  else if (h <= 0) h = int(std::lround(w * vh / vw));
  render::Camera cam = ask.cam ? *ask.cam : v.cam;
  if (ask.part) {
    auto p = *ask.part;
    const double pw = p.x1 - p.x0, ph = p.y1 - p.y0;
    const double grow = ask.blowUp ? std::min(w / (vw * pw), h / (vh * ph)) : 1;
    w = std::max(8, int(std::lround(vw * pw * grow))), h = std::max(8, int(std::lround(vh * ph * grow)));
    cam.crop = p;
  }
  if (ask.quick) set.passes = std::min(set.passes, 16);
  w = std::clamp(w, 8, 16384), h = std::clamp(h, 8, 16384);
  render::RayGather g;
  g.view = v.opt.view, g.arctic = ask.arctic, g.sun = ask.sun;
  g.mesh = [this](const Object& o) { return cache_.mesh(o.id); };
  auto scene = render::gatherRays(doc_, g);
  if (!render::triangleCount(*scene)) print("There is nothing with faces to see, so the picture shows only what is round the model");
  r.job.reset();
  r.set = set, r.w = w, r.h = h, r.shown = -1, r.told = false, r.saveTo = ask.saveTo, r.title = ask.title.empty() ? v.title : ask.title;
  r.loaded.clear();
  r.inView = -1;
  if (ask.inView && ask.part) r.inView = ask.view, r.inPart = *ask.part, r.inCam = saveCameraText(v.cam);
  else if (!ask.quiet) r.open = true, r.front = true;
  r.job = std::make_unique<render::RayPicture>(std::move(scene), cam, w, h, set);
}

std::vector<std::uint8_t> App::renderedPicture() const {
  const RenderTools& r = *render_;
  if (!r.loaded.empty()) return r.loaded;
  return r.job && r.job->passes() > 0 ? r.job->picture(r.set.clean, r.set.exposure) : std::vector<std::uint8_t>{};
}

void App::showFrame(int index) {
  RenderTools& r = *render_;
  const auto a = animation::get(doc_);
  index = std::clamp(index, 0, a.frames - 1);
  const auto f = animation::frame(doc_, a, index);
  ViewPanel& v = views_[std::size_t(r.playing || r.recording ? r.playView : activeView_)];
  if (!r.base) r.base = v.cam;
  v.cam = frameCamera(*r.base, f);
  v.opt.sun = f.sun;
  if (f.sun && !v.opt.rendered && !r.playing) print("SetDisplayMode Rendered shows the shadows");
  r.frame = index;
  lastActive_ = ImGui::GetTime();
}

render::Camera App::frameCamera(render::Camera c, const animation::Frame& f) {
  c.yawDeg += f.turn;
  if (f.eye && f.target) {
    const Vec3 d = *f.eye - *f.target;
    const double l = d.length();
    if (l > 1e-9) {
      c.kind = render::ViewKind::Perspective, c.parallel = false, c.target = *f.target, c.distance = l;
      c.yawDeg = std::atan2(d.y, d.x) * 180 / kPi, c.pitchDeg = std::clamp(std::asin(std::clamp(d.z / l, -1.0, 1.0)) * 180 / kPi, -89.5, 89.5);
    }
  }
  return c;
}

void App::stopAnimation() {
  RenderTools& r = *render_;
  if (r.base && (r.playing || r.recording)) {
    ViewPanel& v = views_[std::size_t(r.playView)];
    v.cam = *r.base;
    v.opt.sun.reset();
  }
  r.base.reset(), r.playing = r.recording = false, r.queue.clear();
}

namespace {
// A page that shows the pictures of an animation one after another.
void writePlayer(const fs::path& dir, const std::vector<std::string>& names) {
  std::ofstream f(dir / "play.html");
  f << "<!doctype html><meta charset=utf-8><title>Animation</title><style>body{margin:0;background:#222;color:#ddd;font:14px sans-serif;text-align:center}img{max-width:100%;max-height:88vh}</style>"
       "<img id=p><p><button onclick='on=!on'>Play / stop</button> <input id=s type=range min=0 value=0 style='width:50%'> <label>Pictures a second <input id=r type=number value=20 min=1 max=60 style='width:4em'></label></p><script>const n=[";
  for (auto& s : names) f << '"' << s << "\",";
  f << "];const a=n.map(x=>{const i=new Image;i.src=x;return i});let k=0,on=true,t=0;const p=document.getElementById('p'),s=document.getElementById('s'),r=document.getElementById('r');s.max=n.length-1;"
       "s.oninput=()=>{on=false;k=+s.value;p.src=a[k].src};p.src=a[0].src;function go(w){if(on&&w-t>1000/r.value){t=w;k=(k+1)%n.length;p.src=a[k].src;s.value=k}requestAnimationFrame(go)}requestAnimationFrame(go)</script>";
}
}  // namespace

void App::renderFrame() {
  RenderTools& r = *render_;
  r.picture.tidy();
  // One drag in the Rendering panel is one step for Undo.
  if (r.editing && !ImGui::IsAnyItemActive()) {
    r.editing = false;
    if (doc_.inTransaction()) doc_.commit();
  }
  if (r.playing || r.recording) {
    if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      const bool rec = r.recording;
      const int left = int(r.queue.size());
      r.job.reset();
      stopAnimation();
      print(rec ? "Stopped with " + count(left, "picture") + " not made" : "Stopped");
      return;
    }
    lastActive_ = ImGui::GetTime();
  }
  if (r.playing && ImGui::GetTime() - r.frameAt >= 1.0 / r.rate) {
    r.frameAt = ImGui::GetTime();
    const int n = r.frame + 1;
    try {
      if (n >= animation::get(doc_).frames) stopAnimation(), print("The animation is over. RecordAnimation makes its pictures.");
      else showFrame(n);
    } catch (const std::exception& e) {
      stopAnimation(), print(std::string("PlayAnimation: ") + e.what());
    }
  }
  // Pictures wanted one after another: of an animation, or of the named views.
  if (r.recording && (!r.job || r.job->done())) {
    try {
      if (r.job) {
        const auto& s = r.queue.front();
        if (!render::writePng(s.path, r.job->picture(r.set.clean, r.set.exposure), r.w, r.h)) throw std::runtime_error("could not write " + s.path);
        r.job.reset(), r.queue.erase(r.queue.begin());
      }
      if (!r.queue.empty()) {
        const auto s = r.queue.front();
        ViewPanel& v = views_[std::size_t(r.playView)];
        if (r.byRays) {
          startPicture(v, {.cam = s.cam, .sun = s.sun, .title = s.name});
        } else {
          const render::Camera was = v.cam;
          const auto sunWas = v.opt.sun;
          v.cam = s.cam, v.opt.sun = s.sun;
          int pw = 0, ph = 0;
          const auto px = pictureOf(v, 1, pw, ph);
          v.cam = was, v.opt.sun = sunWas;
          if (px.empty() || !render::writePng(s.path, px, pw, ph)) throw std::runtime_error("could not write " + s.path);
          r.queue.erase(r.queue.begin());
          v.cam = s.cam, v.opt.sun = s.sun;     // so it can be followed on the screen
        }
      }
      if (r.queue.empty()) {
        const fs::path dir = fs::path(r.written.front()).parent_path();
        if (r.player) {
          std::vector<std::string> names;
          for (auto& p : r.written) names.push_back(fs::path(p).filename().string());
          writePlayer(dir, names);
        }
        stopAnimation();
        print("Saved " + count(int(r.written.size()), "picture") + " in " + dir.string() + (r.player ? "; play.html there shows them in a web browser" : ""));
      }
    } catch (const std::exception& e) {
      r.job.reset();
      stopAnimation();
      print(std::string("Stopped: ") + e.what());
    }
    return;
  }
  // The picture being made: shown afresh now and then, often at first.
  if (r.job) {
    const int n = r.job->passes();
    const bool done = r.job->done();
    lastActive_ = done ? lastActive_ : ImGui::GetTime();
    const bool full = done && !r.told;
    if (n > 0 && (full || (n != r.shown && ImGui::GetTime() - r.shownAt > std::max(0.25, r.tookToShow * 6)))) {
      const auto began = std::chrono::steady_clock::now();
      r.picture.put(gpu_, r.job->picture(r.set.clean && (full || n >= 4), r.set.exposure), r.w, r.h);
      r.shown = n, r.shownAt = ImGui::GetTime();
      r.tookToShow = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();   // big pictures less often
    }
    if (full) {
      r.told = true;
      if (n > 0) {
        const auto px = r.job->picture(r.set.clean, r.set.exposure);
        render::writePng(lastPicture().string(), px, r.w, r.h);
        if (!r.saveTo.empty()) print(render::writePng(r.saveTo, px, r.w, r.h) ? "Saved the picture to " + r.saveTo : "Could not write " + r.saveTo);
        print("The picture is ready: " + std::to_string(r.w) + " x " + std::to_string(r.h) + ", " + std::to_string(n) + (n == 1 ? " pass" : " passes") + " in " + howLong(r.job->seconds()));
      }
    }
  }
  // A light that follows the view, until Enter.
  if (r.looking) {
    ViewPanel& v = views_[std::size_t(r.lookView)];
    const auto o = doc_.get(*r.looking);
    const auto s = o ? lighting::read(*o) : std::nullopt;
    if (!s || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
      v.cam = r.lookBack, r.looking.reset();
      if (s) print("The light stays as it was");
    } else if (std::exchange(r.lookDone, false)) {
      const render::Camera c = v.cam;
      v.cam = r.lookBack, r.looking.reset();
      aimLight(*o, c.eye(), c.forward(), c.distance);
      print("The light shines the way you looked");
    }
  }
}

void App::aimLight(const Object& o, const Vec3& at, const Vec3& dir, double length) {
  const auto s = lighting::read(o);
  if (!s) return;
  lighting::Shape t = *s;
  t.at = at, t.dir = dir;
  if (o.light->kind == LightSource::Spot || o.light->kind == LightSource::Directional) t.length = length;
  if (o.light->kind == LightSource::Rectangular) {
    t.u = (std::abs(dir.z) < 0.95 ? Vec3{0, 0, 1}.cross(dir) : Vec3{1, 0, 0}.cross(dir)).normalized() * s->u.length();
    t.v = dir.cross(t.u).normalized() * s->v.length();
  }
  const BBox b = lighting::litBox(doc_);
  Object k = o;
  k.shape = lighting::make(o.light->kind, t, (b.valid() ? std::max(b.diagonal(), 1.0) : 2000) * 0.02).shape;
  doc_.replace(o.id, k);
}

// The light meant: the one selected, or the only one of its kind.
ObjectPtr App::lightMeant(bool spotOnly) const {
  std::vector<ObjectPtr> fit, picked;
  for (auto& [id, o] : doc_.state().objects) {
    if (!o->light || (spotOnly && o->light->kind != LightSource::Spot)) continue;
    fit.push_back(o);
    if (doc_.selection().count(id)) picked.push_back(o);
  }
  if (picked.size() == 1) return picked[0];
  return picked.empty() && fit.size() == 1 ? fit[0] : nullptr;
}

// ---- commands -----------------------------------------------------------------------------------------

bool App::renderCommand(const std::string& line) {
  std::vector<std::string> w;
  {
    std::stringstream ss(line);
    for (std::string t; ss >> t;) w.push_back(t);
  }
  if (w.empty()) return false;
  RenderTools& r = *render_;
  const std::string h = low(w[0]), a = w.size() > 1 ? low(w[1]) : "";
  std::string rest;
  if (const auto k = line.find(' '); k != std::string::npos) rest = line.substr(k + 1);
  auto say = [&](const std::string& s) { return print(s), true; };
  auto panel = [&](const char* tab) { return r.panel = true, r.tab = tab, true; };
  ViewPanel& v = views_[std::size_t(modelView(activeView_) ? activeView_ : 3)];
  const int vi = int(&v - views_.data());

  // Typed alone these open the panel; with options they are commands like others.
  if (w.size() == 1) {
    if (h == "lights") return panel("Lights");
    if (h == "sun") return panel("Sun");
    if (h == "environments") return panel("Surroundings");
    if (h == "groundplane") return panel("Ground");
    if (h == "rendersettings" || h == "rendering") return panel("Settings");
  }
  try {
    if (h == "render" || h == "renderpreview" || h == "renderarctic") {
      if (r.recording) return say("An animation is being recorded; Esc stops it");
      startPicture(v, {.quick = h == "renderpreview", .arctic = h == "renderarctic", .saveTo = rest});
      return true;
    }
    if (h == "renderwindow" || h == "renderpreviewwindow" || h == "renderinwindow" || h == "renderpreviewinwindow" || h == "renderblowup") {
      if (r.recording) return say("An animation is being recorded; Esc stops it");
      shape_ = ShapePick{};
      shape_.kind = ShapePick::Rect;
      const bool quick = h == "renderpreviewwindow" || h == "renderpreviewinwindow", in = h == "renderinwindow" || h == "renderpreviewinwindow", big = h == "renderblowup";
      shape_.took = [this, quick, in, big](int view, const std::array<double, 4>& p) {
        startPicture(views_[std::size_t(view)], {.quick = quick, .inView = in, .blowUp = big, .view = view, .part = render::Camera::Crop{p[0], p[1], p[2], p[3]}});
      };
      return say("Drag a rectangle round the part to make a picture of");
    }
    if (h == "closerenderwindow") return r.open = false, r.inView = -1, r.recording ? true : (r.job.reset(), true);
    if (h == "saverenderwindowas" || h == "copyrenderwindowtoclipboard") {
      const auto px = renderedPicture();
      if (px.empty()) return say("There is no picture yet; Render makes one");
      if (h[0] == 'c') {
        const std::string trouble = copyPicture(px, r.w, r.h);
        return say(trouble.empty() ? "Copied the picture" : trouble);
      }
      std::string path = rest.empty() ? saveFileDialog("Save the picture", {{"PNG picture", {"png"}}}, "Rendering.png") : rest;
      if (path.empty()) return rest.empty() && !nativeDialogsAvailable() ? say("Type a name after it: SaveRenderWindowAs picture.png") : true;
      if (fs::path(path).extension().empty()) path += ".png";
      return say(render::writePng(path, px, r.w, r.h) ? "Saved the picture to " + path : "Could not write " + path);
    }
    if (h == "renderopenlastrendering" || h == "renderopenrenderimage") {
      std::string path = h == "renderopenlastrendering" ? lastPicture().string() : rest;
      if (path.empty()) path = openFileDialog("Open a picture", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga"}}});
      if (path.empty()) return true;
      int pw = 0, ph = 0, n = 0;
      unsigned char* px = nullptr;
      std::ifstream f(fs::path(path), std::ios::binary);
      const std::string bytes((std::istreambuf_iterator<char>(f)), {});
      if (!bytes.empty()) px = stbi_load_from_memory(reinterpret_cast<const unsigned char*>(bytes.data()), int(bytes.size()), &pw, &ph, &n, 4);
      if (!px) return say(h == "renderopenlastrendering" ? "There is no picture from before" : "Could not read " + path);
      r.job.reset();
      r.loaded.assign(px, px + std::size_t(pw) * ph * 4), r.w = pw, r.h = ph, r.title = fs::path(path).filename().string();
      stbi_image_free(px);
      r.picture.put(gpu_, r.loaded, pw, ph);
      return r.open = r.front = true, true;
    }
    // ---- animations
    if (h == "playanimation" || h == "recordanimation" || h == "batchrendernamedviews") {
      if (r.playing || r.recording) stopAnimation();
      r.job.reset();
      r.playView = vi;
      if (h == "playanimation") {
        if (const double n = std::atof(a.c_str()); n > 0) r.rate = std::clamp(n, 1.0, 60.0);
        animation::frame(doc_, animation::get(doc_), 0);
        r.base = v.cam, r.playing = true, r.frameAt = ImGui::GetTime();
        showFrame(0);
        return say("Esc stops");
      }
      // RecordAnimation View|Render [folder]
      std::string folder;
      const bool word = a == "view" || a == "render";
      if (const auto k = word ? rest.find(' ') : 0; word && k != std::string::npos) folder = rest.substr(k + 1);
      else if (!word) folder = rest;
      const bool batch = h[0] == 'b';
      if (folder.empty()) folder = fs::path(freePicturePath(batch ? AK_APP_NAME " views" : AK_APP_NAME " animation")).replace_extension().string();
      r.byRays = batch || a == "render", r.player = !batch;
      std::vector<RenderTools::Shot> shots;
      char name[80];
      if (batch) {
        for (auto& [k, text] : doc_.state().notes) {
          render::Camera c = v.cam;
          if (k.rfind("view:", 0) != 0 || !cameraFromText(text, c)) continue;
          std::string file = k.substr(5);
          for (char& q : file)
            if (std::string("\\/:*?\"<>|").find(q) != std::string::npos || (unsigned char)q < 32) q = '_';
          shots.push_back({c, std::nullopt, (fs::path(folder) / (file + ".png")).string(), k.substr(5)});
        }
        if (shots.empty()) return say("There are no named views. NamedView Save <name> keeps one.");
      } else {
        const auto an = animation::get(doc_);
        for (int i = 0; i < an.frames; ++i) {
          const auto f = animation::frame(doc_, an, i);
          std::snprintf(name, sizeof name, "picture %05d.png", i + 1);
          shots.push_back({frameCamera(v.cam, f), f.sun, (fs::path(folder) / name).string(), "picture " + std::to_string(i + 1) + " of " + std::to_string(an.frames)});
        }
      }
      std::error_code ec;
      fs::create_directories(folder, ec);
      if (ec) return say("Could not make the folder " + folder);
      r.written.clear();
      for (auto& s : shots) r.written.push_back(s.path);
      r.queue = std::move(shots), r.base = v.cam, r.recording = true;
      return say("Making " + count(int(r.queue.size()), "picture") + ". Esc stops.");
    }
    if (h == "viewfirstframe" || h == "viewlastframe" || h == "viewnextframe" || h == "viewpreviousframe" || h == "viewframenumber") {
      if (r.playing || r.recording) stopAnimation();
      const auto an = animation::get(doc_);
      int n = h == "viewfirstframe" ? 0 : h == "viewlastframe" ? an.frames - 1 : h == "viewnextframe" ? r.frame + 1 : h == "viewpreviousframe" ? r.frame - 1 : std::atoi(a.c_str()) - 1;
      n = std::clamp(n, 0, std::max(0, an.frames - 1));
      showFrame(n);
      const auto f = animation::frame(doc_, an, n);
      return say("Picture " + std::to_string(n + 1) + " of " + std::to_string(an.frames) + (f.label.empty() ? "" : ": " + f.label));
    }
    // ---- lights and views
    if (h == "setspotlighttoview" || h == "setviewtospotlight" || h == "editlightbylooking") {
      const auto o = lightMeant(h != "editlightbylooking");
      if (!o) return say(h == "editlightbylooking" ? "Select one light first" : "Select one spotlight first");
      if (v.cam.kind != render::ViewKind::Perspective) return say("This works in the perspective view; click in it first");
      if (h == "setspotlighttoview") return saveView(v), aimLight(*o, v.cam.eye(), v.cam.forward(), v.cam.distance), true;
      const auto s = lighting::read(*o);
      if (!s) return say("That light could not be read");
      if (h == "editlightbylooking") r.looking = o->id, r.lookView = vi, r.lookBack = v.cam;
      saveView(v);
      animation::Frame f;
      f.eye = s->at, f.target = s->at + s->dir * std::max(s->length, 1.0);
      v.cam = frameCamera(v.cam, f);
      return h == "editlightbylooking" ? say("You look out of the light. Turn and move the view, then press Enter; Esc leaves the light alone.") : true;
    }
    // ---- display meshes
    if (h == "showrendermesh" || h == "hiderendermesh" || h == "togglerendermesh") {
      const auto& sel = doc_.selection();
      if (h == "hiderendermesh" && sel.empty()) return r.meshes.clear(), true;
      if (sel.empty()) return say("Select objects first");
      for (auto id : sel) {
        if (h[0] == 'h' || (h[0] == 't' && r.meshes.count(id))) r.meshes.erase(id);
        else r.meshes.insert(id);
      }
      return true;
    }
    if (h == "triangulaterendermeshes") return say("The meshes objects are shown with are triangles already");
  } catch (const std::exception& e) {
    return say(w[0] + ": " + e.what());
  }
  return false;
}

std::vector<render::OverlayLine> App::renderMeshOverlay() const {
  std::vector<render::OverlayLine> out;
  for (auto id : render_->meshes) {
    const auto o = doc_.get(id);
    const auto m = o && doc_.isVisible(*o) ? cache_.mesh(id) : nullptr;
    if (!m) continue;
    auto at = [&](std::size_t i) {
      const auto k = m->indices[i] * 3;
      return m->origin + Vec3{m->positions[k], m->positions[k + 1], m->positions[k + 2]};
    };
    for (std::size_t t = 0; t + 2 < m->indices.size() && out.size() < 600000; t += 3)
      for (std::size_t q = 0; q < 3; ++q)
        if (m->indices[t + q] < m->indices[t + (q + 1) % 3] || m->indices.size() < 60000) out.push_back({at(t + q), at(t + (q + 1) % 3), Color{60, 90, 200}});
  }
  return out;
}

// ---- windows --------------------------------------------------------------------------------------------

// The part of a view that RenderInWindow filled, over the view.
void App::renderOver(int index, ImDrawList* dl, ImVec2 p0, ImVec2 size) {
  RenderTools& r = *render_;
  if (r.inView != index || !r.picture.view()) return;
  if (saveCameraText(views_[std::size_t(index)].cam) != r.inCam) return void(r.inView = -1);   // the view moved: it no longer fits
  const ImVec2 a{p0.x + float(r.inPart.x0) * size.x, p0.y + float(r.inPart.y0) * size.y}, b{p0.x + float(r.inPart.x1) * size.x, p0.y + float(r.inPart.y1) * size.y};
  dl->AddImage(ImTextureRef(ImTextureID(r.picture.view())), a, b);
  dl->AddRect(a, b, IM_COL32(60, 100, 200, 200));
}

void App::renderWindows() {
  RenderTools& r = *render_;
  const float k = uiPx();
  if (r.open) {
    const ImVec2 room = ImGui::GetMainViewport()->Size;
    ImGui::SetNextWindowSize({std::min(room.x * 0.62f, 900 * k), std::min(room.y * 0.72f, 640 * k)}, ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowPos({room.x * 0.2f, room.y * 0.16f}, ImGuiCond_FirstUseEver);
    if (r.front) ImGui::SetNextWindowFocus(), r.front = false;
    if (ImGui::Begin("Render", &r.open, ImGuiWindowFlags_NoCollapse)) {
      const bool busy = r.job && !r.job->done();
      if (r.recording) {
        if (ImGui::Button("Stop")) r.queue.clear(), r.job.reset(), stopAnimation(), print("Stopped");
      } else if (busy) {
        if (ImGui::Button("Stop")) r.job->stop();
      } else if (ImGui::Button("Render again")) {
        runShortcut("Render");
      }
      ImGui::SameLine();
      const bool any = r.picture.view() != nullptr;
      ImGui::BeginDisabled(!any);
      if (ImGui::Button("Save as...")) runShortcut("SaveRenderWindowAs");
      ImGui::SameLine();
      if (ImGui::Button("Copy")) runShortcut("CopyRenderWindowToClipboard");
      ImGui::EndDisabled();
      ImGui::SameLine();
      if (ImGui::Button("Settings")) r.panel = true, r.tab = "Settings";
      ImGui::SameLine();
      ImGui::Checkbox("Real size", &r.realSize);
      if (r.job) {
        // These only change how the light gathered so far is shown.
        ImGui::SameLine();
        bool again = ImGui::Checkbox("Clean", &r.set.clean);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(130 * k);
        float e = float(r.set.exposure);
        if (ImGui::SliderFloat("Brightness", &e, -4, 4, "%.1f")) r.set.exposure = e, again = true;
        if (again && r.job->passes() > 0) r.picture.put(gpu_, r.job->picture(r.set.clean, r.set.exposure), r.w, r.h);
        char b[200];
        std::snprintf(b, sizeof b, "%s   %d x %d   %d of %d passes, %s", r.title.c_str(), r.w, r.h, r.job->passes(), r.job->wanted(), howLong(r.job->seconds()).c_str());
        ImGui::ProgressBar(float(r.job->passes()) / float(std::max(1, r.job->wanted())), {-1, 0}, b);
      } else {
        ImGui::Text("%s   %d x %d", r.title.c_str(), r.w, r.h);
      }
      if (ImGui::BeginChild("picture", {0, 0}, 0, ImGuiWindowFlags_HorizontalScrollbar) && any && r.picture.width() > 0) {
        const float dpi = ImGui::GetIO().DisplayFramebufferScale.x;
        ImVec2 s{r.picture.width() / dpi, r.picture.height() / dpi};
        const ImVec2 have = ImGui::GetContentRegionAvail();
        if (!r.realSize) {
          const float f = std::min(have.x / s.x, have.y / s.y);
          s.x *= f, s.y *= f;
          ImGui::SetCursorPos({std::max(0.f, (have.x - s.x) / 2), std::max(0.f, (have.y - s.y) / 2)});
        }
        const ImVec2 p = ImGui::GetCursorScreenPos();
        if (r.set.clearBackground) {   // squares where it is see-through
          auto* dl = ImGui::GetWindowDrawList();
          dl->PushClipRect(p, {p.x + s.x, p.y + s.y}, true);
          const float q = 12 * k;
          for (int y = 0; y * q < s.y; ++y)
            for (int x = 0; x * q < s.x; ++x) dl->AddRectFilled({p.x + x * q, p.y + y * q}, {p.x + (x + 1) * q, p.y + (y + 1) * q}, (x + y) % 2 ? IM_COL32(200, 200, 200, 255) : IM_COL32(235, 235, 235, 255));
          dl->PopClipRect();
        }
        ImGui::Image(ImTextureRef(ImTextureID(r.picture.view())), s);
      } else if (!any) {
        ImGui::TextDisabled("Gathering light...");
      }
      ImGui::EndChild();
    }
    ImGui::End();
    if (!r.open && !r.recording) r.job.reset();
  }
  if (r.panel) renderPanel();
}

namespace {
bool colour(const char* label, Color& c) {
  float f[3] = {c.r / 255.f, c.g / 255.f, c.b / 255.f};
  if (!ImGui::ColorEdit3(label, f, ImGuiColorEditFlags_DisplayHex)) return false;
  auto q = [](float x) { return std::uint8_t(std::lround(std::clamp(x, 0.f, 1.f) * 255)); };
  c = Color{q(f[0]), q(f[1]), q(f[2]), c.a};
  return true;
}
bool slide(const char* label, double& v, double lo, double hi, const char* fmt = "%.0f") { return ImGui::SliderScalar(label, ImGuiDataType_Double, &v, &lo, &hi, fmt); }
bool number(const char* label, double& v, const char* fmt = "%.6g") { return ImGui::InputDouble(label, &v, 0, 0, fmt); }
}  // namespace

// The settings of the lights picked, in Properties and in the Rendering panel.
void App::lightProperties(const std::vector<ObjectId>& ids) {
  if (ids.empty()) return;
  const auto first = doc_.get(ids.front());
  if (!first || !first->light) return;
  LightSource l = *first->light;
  bool ch = false;
  if (!props::begin("light")) return;
  static const char* kinds[] = {"Point light", "Spotlight", "Light from one direction", "Line that shines", "Panel that shines"};
  props::say("Type", ids.size() > 1 ? (std::to_string(ids.size()) + " lights").c_str() : kinds[int(l.kind)]);
  props::row("On");
  ch |= ImGui::Checkbox("##on", &l.on);
  props::row("Colour");
  ch |= colour("##colour", l.color);
  props::row("Strength");
  ch |= slide("##power", l.power, 0, 400, "%.0f %%");
  if (l.kind != LightSource::Directional) {
    props::row("Full at (mm)");
    ch |= number("##reach", l.reach);
    ImGui::SetItemTooltip("This far away it lights as strongly as the sun");
  }
  if (l.kind == LightSource::Spot) {
    props::row("Hard rim");
    ch |= slide("##hard", l.hardness, 0, 100, "%.0f %%");
  }
  props::row("Shadows");
  ch |= slide("##shadow", l.shadow, 0, 100, "%.0f %%");
  props::end();
  if (!ch) return;
  RenderTools& r = *render_;
  l.reach = std::max(1.0, l.reach);
  if (!r.editing && !doc_.inTransaction() && ImGui::IsAnyItemActive()) doc_.begin("Edit light"), r.editing = true;
  const LightSource was = *first->light;
  Transaction t(doc_, "Edit light");
  for (auto id : ids) {
    const auto o = doc_.get(id);
    if (!o || !o->light) continue;
    Object q = *o;
    // Only what was changed, so that lights picked together keep the rest.
    if (l.on != was.on) q.light->on = l.on;
    if (!(l.color == was.color)) q.light->color = l.color;
    if (l.power != was.power) q.light->power = l.power;
    if (l.reach != was.reach) q.light->reach = l.reach;
    if (l.hardness != was.hardness) q.light->hardness = l.hardness;
    if (l.shadow != was.shadow) q.light->shadow = l.shadow;
    doc_.replace(id, q);
  }
}

void App::renderPanel() {
  RenderTools& r = *render_;
  const float k = uiPx();
  const ImVec2 room = ImGui::GetMainViewport()->Size;
  ImGui::SetNextWindowPos({room.x * 0.62f, room.y * 0.2f}, ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowSize({360 * k, 420 * k}, ImGuiCond_FirstUseEver);
  if (!r.tab.empty()) ImGui::SetNextWindowFocus();
  const std::string want = std::exchange(r.tab, "");
  if (!ImGui::Begin("Rendering", &r.panel, ImGuiWindowFlags_NoCollapse)) return ImGui::End();
  auto tab = [&](const char* name) { return ImGui::BeginTabItem(name, nullptr, want == name ? ImGuiTabItemFlags_SetSelected : 0); };
  // A drag is one step for Undo.
  auto keep = [&](const auto& now, const auto& was, auto set) {
    if (now == was) return;
    if (!r.editing && !doc_.inTransaction() && ImGui::IsAnyItemActive()) doc_.begin("Edit rendering"), r.editing = true;
    set(doc_, now);
  };
  if (ImGui::BeginTabBar("tabs")) {
    ImGui::PushItemWidth(std::max(120 * k, ImGui::GetContentRegionAvail().x * 0.55f));
    if (tab("Lights")) {
      std::vector<ObjectId> picked;
      if (ImGui::Button("Add...")) ImGui::OpenPopup("add light");
      if (ImGui::BeginPopup("add light")) {
        for (auto [label, cmd] : {std::pair{"Point light", "PointLight"}, {"Spotlight", "Spotlight"}, {"Line that shines", "LinearLight"}, {"Panel that shines", "RectangularLight"}, {"Light from one direction", "DirectionalLight"}})
          if (ImGui::MenuItem(label)) runShortcut(cmd);
        ImGui::EndPopup();
      }
      static const char* kinds[] = {"Point", "Spot", "Direction", "Line", "Panel"};
      if (ImGui::BeginTable("lights", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH)) {
        ImGui::TableSetupColumn("on", ImGuiTableColumnFlags_WidthFixed, 26 * k);
        ImGui::TableSetupColumn("name");
        ImGui::TableSetupColumn("kind", ImGuiTableColumnFlags_WidthFixed, 80 * k);
        const auto objects = doc_.state().objects;
        for (auto& [id, o] : objects) {
          if (!o->light) continue;
          const bool sel = doc_.selection().count(id) > 0;
          if (sel) picked.push_back(id);
          ImGui::PushID(int(id));
          ImGui::TableNextRow();
          ImGui::TableNextColumn();
          bool on = o->light->on;
          if (ImGui::Checkbox("##on", &on)) {
            Object q = *o;
            q.light->on = on;
            doc_.replace(id, q);
          }
          ImGui::TableNextColumn();
          if (ImGui::Selectable((o->name.empty() ? "Light " + std::to_string(id) : o->name).c_str(), sel, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap)) {
            if (ImGui::GetIO().KeyCtrl) doc_.select(id, !sel);
            else doc_.selectOnly({id});
          }
          ImGui::TableNextColumn();
          ImGui::TextUnformatted(kinds[int(o->light->kind)]);
          ImGui::PopID();
        }
        ImGui::EndTable();
      }
      if (picked.empty()) ImGui::TextDisabled("Pick a light to change it");
      else ImGui::Separator(), lightProperties(picked);
      ImGui::EndTabItem();
    }
    if (tab("Sun")) {
      const auto was = lighting::sun(doc_);
      auto s = was;
      ImGui::Checkbox("The sun shines", &s.on);
      ImGui::BeginDisabled(!s.on);
      slide("Strength", s.strength, 0, 300, "%.0f %%");
      int by = s.byHand ? 0 : 1;
      ImGui::RadioButton("By direction", &by, 0);
      ImGui::SameLine();
      ImGui::RadioButton("By place and time", &by, 1);
      s.byHand = by == 0;
      if (s.byHand) {
        slide("From north", s.azimuth, 0, 360, "%.1f°");
        slide("Height", s.altitude, 0, 90, "%.1f°");
      } else {
        static const std::tuple<const char*, double, double, double> places[] = {
            {"Panjim", 15.49, 73.83, 5.5}, {"Coimbatore", 11.02, 76.96, 5.5}, {"Chennai", 13.08, 80.27, 5.5}, {"Bengaluru", 12.97, 77.59, 5.5}, {"Mumbai", 19.08, 72.88, 5.5}, {"Delhi", 28.61, 77.21, 5.5}, {"Kolkata", 22.57, 88.36, 5.5},
            {"Hyderabad", 17.39, 78.49, 5.5}, {"Kathmandu", 27.72, 85.32, 5.75}, {"Dubai", 25.20, 55.27, 4}, {"Singapore", 1.35, 103.82, 8}, {"London", 51.51, -0.13, 0}, {"New York", 40.71, -74.01, -5}, {"Los Angeles", 34.05, -118.24, -8}, {"Sydney", -33.87, 151.21, 10}};
        const char* here = "Another place";
        for (auto& [n, la, lo, z] : places)
          if (std::abs(la - s.latitude) < 0.01 && std::abs(lo - s.longitude) < 0.01) here = n;
        if (ImGui::BeginCombo("Place", here)) {
          for (auto& [n, la, lo, z] : places)
            if (ImGui::Selectable(n, here == n)) s.latitude = la, s.longitude = lo, s.zone = z;
          ImGui::EndCombo();
        }
        number("Latitude", s.latitude), number("Longitude", s.longitude), number("Hours ahead of UTC", s.zone);
        int d[3] = {s.day, s.month, s.year};
        if (ImGui::InputInt3("Day, month, year", d)) s.day = std::clamp(d[0], 1, 31), s.month = std::clamp(d[1], 1, 12), s.year = std::clamp(d[2], 1900, 2200);
        char t[20];
        std::snprintf(t, sizeof t, "%02d:%02d", int(s.hours), int(std::lround(s.hours * 60)) % 60);
        slide("Time", s.hours, 0, 24, t);
        s.latitude = std::clamp(s.latitude, -90.0, 90.0), s.longitude = std::clamp(s.longitude, -180.0, 180.0);
        double az, al;
        lighting::solarPosition(s, az, al);
        ImGui::TextDisabled(al > 0 ? "%.1f° high, %.1f° from north" : "It has set (%.1f°)", al, az);
      }
      number("North, from Y (degrees)", s.north);
      ImGui::EndDisabled();
      keep(s, was, lighting::setSun);
      ImGui::EndTabItem();
    }
    if (tab("Surroundings")) {
      const auto was = lighting::surroundings(doc_);
      auto s = was;
      static const char* names[] = {"Studio", "Sky with the sun", "One colour", "Two colours", "Panorama picture"};
      int kind = int(s.kind);
      if (ImGui::Combo("Kind", &kind, names, 5) && !(kind == Surroundings::Picture && s.picture.empty())) s.kind = Surroundings::Kind(kind);
      else if (kind == Surroundings::Picture && s.picture.empty() && kind != int(s.kind)) r.wantPanorama = true;
      if (s.kind == Surroundings::Plain || s.kind == Surroundings::Gradient) colour(s.kind == Surroundings::Plain ? "Colour" : "Above", s.top);
      if (s.kind == Surroundings::Gradient) colour("Below", s.bottom);
      if (s.kind == Surroundings::Picture && ImGui::Button("Another picture...")) r.wantPanorama = true;
      slide("Strength", s.strength, 0, 300, "%.0f %%");
      slide("Turned by", s.turn, 0, 360, "%.0f°");
      keep(s, was, lighting::setSurroundings);
      if (std::exchange(r.wantPanorama, false))
        if (const auto p = openFileDialog("Panorama picture", {{"Pictures", pictures::extensions()}}); !p.empty()) try {
            auto q = lighting::surroundings(doc_);
            Transaction t(doc_, "Panorama");
            q.picture = keepPicture(doc_, p), q.kind = Surroundings::Picture;
            lighting::setSurroundings(doc_, q);
          } catch (const std::exception& e) {
            print(e.what());
          }
      ImGui::EndTabItem();
    }
    if (tab("Ground")) {
      const auto was = lighting::ground(doc_);
      auto g = was;
      ImGui::Checkbox("There is a ground", &g.on);
      ImGui::BeginDisabled(!g.on);
      ImGui::Checkbox("Under the lowest object", &g.automatic);
      if (!g.automatic) number("Height (mm)", g.height);
      ImGui::Checkbox("Shows only shadows", &g.shadowOnly);
      materialCombo("Material", doc_, g.material, "(plain light grey)");
      ImGui::EndDisabled();
      keep(g, was, lighting::setGround);
      ImGui::EndTabItem();
    }
    if (tab("Settings")) {
      const auto was = lighting::settings(doc_);
      auto s = was;
      ImGui::InputInt("Width", &s.width, 0), ImGui::InputInt("Height", &s.height, 0);
      s.width = std::clamp(s.width, 0, 16384), s.height = std::clamp(s.height, 0, 16384);
      ImGui::TextDisabled("0 makes it as large as the view");
      for (auto [n, a, b] : {std::tuple{"HD", 1920, 1080}, {"4K", 3840, 2160}, {"A4 at 200 dpi", 2339, 1654}, {"As the view", 0, 0}}) {
        if (ImGui::SmallButton(n)) s.width = a, s.height = b;
        ImGui::SameLine();
      }
      ImGui::NewLine();
      int quality = s.passes <= 24 ? 0 : s.passes <= 80 ? 1 : s.passes <= 300 ? 2 : 3;
      static const int passes[] = {16, 64, 200, 1000};
      if (ImGui::Combo("Quality", &quality, "Quick\0Fair\0Good\0Best\0")) s.passes = passes[quality];
      ImGui::InputInt("Rays for each pixel", &s.passes, 0), s.passes = std::clamp(s.passes, 1, 100000);
      ImGui::SliderInt("Light passed on", &s.bounces, 1, 24, "%d times");
      ImGui::Checkbox("Take the last noise away", &s.clean);
      ImGui::Checkbox("See-through background", &s.clearBackground);
      slide("Brightness", s.exposure, -4, 4, "%.1f stops");
      number("Sharp at (mm, 0 everywhere)", s.focus), number("Lens opening (mm)", s.aperture);
      s.focus = std::max(0.0, s.focus), s.aperture = std::max(0.0, s.aperture);
      if (ImGui::Button("Pick what is sharp")) runShortcut("SetViewFocusDistance");
      keep(s, was, lighting::setSettings);
      ImGui::Separator();
      if (ImGui::Button("Render", {-1, 0})) runShortcut("Render");
      ImGui::EndTabItem();
    }
    ImGui::PopItemWidth();
    ImGui::EndTabBar();
  }
  ImGui::End();
}

}  // namespace ak::app
