#include "script.hpp"

#include <akriti/ai/tool_list.hpp>
#include <akriti/ai/window.hpp>
#include <akriti/geometry.hpp>

#if AKRITI_HAVE_RENDER
#include <akriti/render/detail.hpp>
#include <akriti/render/offscreen.hpp>
#include <akriti/render/raytrace.hpp>
#endif

#include <Message.hxx>
#include <Message_Messenger.hxx>
#include <Message_Printer.hxx>

#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <sstream>

namespace ak::cli {

using ai::json;
namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string dump(const json& j) { return j.dump(-1, ' ', false, json::error_handler_t::replace); }
bool isPicture(const std::string& p) {
  const auto e = u8(p).extension();
  return e == ".png" || e == ".PNG";
}
void put(const std::string& path, const std::vector<std::uint8_t>& bytes) {
  std::ofstream f(u8(path), std::ios::binary);
  f.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
  if (!f.flush()) throw std::runtime_error("could not write " + path);
}
std::vector<std::uint8_t> unpack(const std::string& s) {
  std::vector<std::uint8_t> out;
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    const int d = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1;
    if (d < 0) continue;
    v = v << 6 | std::uint32_t(d);
    if ((bits += 6) >= 8) bits -= 8, out.push_back(std::uint8_t(v >> bits & 255));
  }
  return out;
}

#if AKRITI_HAVE_RENDER
// One graphics card for the whole run; without one, pictures are made by following light.
struct Eye {
  render::Gpu gpu;
  render::SceneCache cache{gpu};
  render::ViewportRenderer view{gpu, cache};
};
Eye* eye() {
  static std::unique_ptr<Eye> e;
  static bool tried = false;
  if (!tried) {
    tried = true;
    try {
      e = std::make_unique<Eye>();
      render::printDetailsWith(e->gpu);
    } catch (const std::exception&) {
    }
  }
  return e.get();
}
std::vector<std::uint8_t> look(const Document& d, const ai::PictureRequest& q) {
  render::Camera cam;
  std::string n = q.view == "active" ? "perspective" : q.view;
  n[0] = char(std::toupper((unsigned char)n[0]));
  cam.setView(render::viewFromName(n));
  cam.yawDeg += q.turn;
  BBox b;
  if (q.ids.empty()) b = d.boundingBox();
  for (auto id : q.ids)
    if (auto o = d.get(id)) b.add(geom::boundingBox(o->shape));
  if (!b.valid()) throw ai::ToolError("The 3D model is empty");
  cam.zoomExtents(b, double(q.width) / q.height);
  std::vector<std::uint8_t> px;
  if (Eye* e = eye()) {
    render::DisplayOptions o;
    o.shaded = q.style != "wireframe";
    o.xray = q.style == "xray";
    o.rendered = q.style == "rendered";
    o.showHidden = o.showSelection = false;
    e->view.resize(std::uint32_t(q.width), std::uint32_t(q.height));
    e->view.render(d, cam, o);
    px = e->view.readPixels();
  } else {
    auto s = lighting::settings(d);
    s.passes = std::min(s.passes, 24);
    px = render::rayPicture(d, cam, q.width, q.height, s);
  }
  std::vector<std::pair<std::array<double, 2>, std::string>> labels;
  for (const auto& [at, text] : q.labels) {
    double x, y;
    if (cam.project(at, std::uint32_t(q.width), std::uint32_t(q.height), x, y)) labels.push_back({{x, y}, text});
  }
  ai::writeLabels(px, q.width, q.height, labels);
  auto png = render::encodePng(px, q.width, q.height);
  if (png.empty()) throw ai::ToolError("The picture could not be made");
  return png;
}
#endif

// One call in the open window. The person answers its questions there.
json inWindow(const std::string& tool, const json& args) {
  static std::unique_ptr<pipe::Client> link;
  if (!link) link = ai::findWindow();
  if (!link) throw std::runtime_error(ai::kNoWindow);
  static int n = 0;
  const int id = ++n;
  if (!link->send(dump({{"type", "call"}, {"id", id}, {"client", {{"name", AK_APP_SLUG "-cli"}}}, {"tool", tool}, {"args", args}}))) throw std::runtime_error(AK_APP_NAME " was closed");
  for (std::string l; link->receive(l, -1) == pipe::Client::Got::Line;) {
    const json m = json::parse(l, nullptr, false);
    if (m.is_object() && m.value("id", 0) == id && m.contains("result")) return m["result"];
  }
  throw std::runtime_error(AK_APP_NAME " was closed before it finished this");
}
struct Seen {
  json data;
  std::vector<std::uint8_t> png;
};
Seen parts(const json& r) {
  Seen s;
  std::string text;
  for (auto& c : r["content"]) {
    if (c.value("type", "") == "text") text += c["text"].get<std::string>();
    else if (c.value("type", "") == "image") s.png = unpack(c["data"].get<std::string>());
  }
  if (r.value("isError", false)) throw std::runtime_error(text);
  s.data = json::parse(text, nullptr, false);
  if (s.data.is_discarded()) s.data = text;
  return s;
}

// What the script gave goes to standard output, what it did to standard error, so that the first can be piped.
void tell(const json& r, bool all, bool printed) {
  if (all) {
    std::cout << dump(r) << "\n";
    return;
  }
  if (!printed && r.contains("printed")) {
    if (r["printed"].is_array()) for (auto& l : r["printed"]) std::cout << l.get<std::string>() << "\n";
    else std::cout << r["printed"].get<std::string>() << "\n";
  }
  if (r.contains("result")) std::cout << (r["result"].is_string() ? r["result"].get<std::string>() : dump(r["result"])) << "\n";
  std::string did;
  for (const char* k : {"made", "changed", "removed", "not_valid", "undone", "saved", "on_page"})
    if (r.contains(k)) did += (did.empty() ? "" : ", ") + std::string(k == std::string("not_valid") ? "not valid" : k == std::string("on_page") ? "on page" : k) + " " + (r[k].is_string() ? r[k].get<std::string>() : dump(r[k]));
  std::cout.flush();
  if (!did.empty()) std::cerr << did << "\n";
}

}  // namespace

std::string readAll(const std::string& path) {
  if (path == "-") return {std::istreambuf_iterator<char>(std::cin), {}};
  std::ifstream f(u8(path), std::ios::binary);
  if (!f) throw std::runtime_error("cannot open " + path);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}

void setUp(ai::Headless& h) {
  Message::DefaultMessenger()->ChangePrinters().Clear();   // the geometry kernel's own chatter
  h.print = [](const std::string& s) { std::cout << s << std::endl; };
#if AKRITI_HAVE_RENDER
  h.eye = look;
#endif
}

// Only a 2D drawing in it: a picture shows that.
static bool flat(ai::Headless& h) {
  h.prepare();
  return !h.drawing()->order().empty() && onefile::modelOnly(h.doc(), *h.links()).empty();
}

void write(ai::Headless& h, const std::string& path, const std::string& view) {
  if (isPicture(path)) {
    json q{{"width", 1280}, {"height", 800}};
    q["view"] = !view.empty() ? view : flat(h) ? "draft" : "perspective";
    ai::ToolBox box(h);
    put(path, box.call("see_view", q, {}).png);
  } else {
#if AKRITI_HAVE_RENDER
    for (auto& [id, o] : h.doc().state().objects)
      if (o->detail && (o->detail->display == "Shaded" || o->detail->display == "Ghosted" || o->detail->display == "Rendered")) {
        eye();   // shaded details on pages need it
        break;
      }
#endif
    h.write(path);
  }
  std::cerr << "wrote " << path << "\n";
}

int script(const ScriptJob& job) {
  json args{{"code", job.code}};
  if (!job.file.empty() && job.file != "-") args["label"] = u8(job.file).filename().string();
  if (job.live) {
    if (!job.in.empty()) throw std::runtime_error("-i is for work without a window; in the open window a script uses open(path)");
    const Seen r = parts(inWindow("run_script", args));
    tell(r.data, job.json, false);
    for (auto& o : job.out) {
      if (!isPicture(o)) throw std::runtime_error("with --live, -o takes pictures only; a script saves with save(path) or exportTo(path)");
      put(o, parts(inWindow("see_view", {{"view", job.view.empty() ? "perspective" : job.view}})).png);
      std::cerr << "wrote " << o << "\n";
    }
    return 0;
  }
  ai::Headless h;
  setUp(h);
  if (job.json) h.print = {};
  h.args = job.args;
  for (auto& i : job.in) h.load(i);
  ai::ToolBox box(h);
  const auto r = box.call("run_script", args, {AK_APP_SLUG "-cli", "", false});
  tell(r.data, job.json, true);
  if (job.json) h.print = {};
  for (auto& o : job.out) write(h, o, job.view);
  return 0;
}

int see(const std::string& in, const std::string& view, const std::string& out, bool live) {
  if (live) put(out, parts(inWindow("see_view", {{"view", view.empty() ? "active" : view}})).png);
  else {
    ai::Headless h;
    setUp(h);
    h.load(in);
    write(h, out, view);
    return 0;
  }
  std::cerr << "wrote " << out << "\n";
  return 0;
}

int model(const std::string& in, bool live) {
  if (live) {
    std::cout << dump(parts(inWindow("get_model", json::object())).data) << "\n";
    return 0;
  }
  ai::Headless h;
  setUp(h);
  h.load(in);
  ai::ToolBox box(h);
  std::cout << dump(box.call("get_model", json::object(), {}).data) << "\n";
  return 0;
}

int guide(const std::string& words) {
  if (words.empty()) {
    std::cout << ai::scriptGuide() << "\n";
    return 0;
  }
  ai::Headless h;
  setUp(h);
  ai::ToolBox box(h);
  const json r = box.call("run_script", {{"code", "find(" + dump(words) + ")"}}, {}).data;
  std::cout << (r["result"].is_string() ? r["result"].get<std::string>() : dump(r["result"])) << "\n";
  return 0;
}

}  // namespace ak::cli
