// Draws a 2D drawing with the graphics card: every line and filled piece of
// the drawing sits in one buffer, so panning and zooming only change a few numbers.
#pragma once

#include <akriti/draft/display.hpp>
#include <akriti/render/gpu.hpp>

#include <cstdint>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace ak::app {

struct Batch {
  WGPUBuffer buffer = nullptr;
  std::uint64_t capacity = 0;
  std::uint32_t count = 0;
  std::uint64_t version = 0;    // changes with every upload
  draft::P2 origin;
  // Pictures among the pieces: corners and places in the picture, four numbers a corner.
  struct Sheet { std::string file; std::uint32_t first = 0, count = 0, after = 0; };
  std::vector<Sheet> pictures;
  WGPUBuffer corners = nullptr;
  std::uint64_t cornerCapacity = 0;
  Batch() = default;
  Batch(const Batch&) = delete;
  Batch& operator=(const Batch&) = delete;
  ~Batch() { if (buffer) wgpuBufferRelease(buffer); if (corners) wgpuBufferRelease(corners); }
};

// Where a drawing appears: the drawing point at the middle of a pixel box, and the scale.
struct Placement {
  draft::P2 center;             // drawing units
  double pixel = 1;             // drawing units per pixel
  double angle = 0;             // this direction of the drawing points to the right
  float x = 0, y = 0;           // that point on the picture, pixels from the top left
  int cx = 0, cy = 0, cw = 0, ch = 0;   // only draw inside this box; cw 0 = everywhere
  bool operator==(const Placement&) const = default;
};
struct Ink {
  bool tint = false;            // draw in `color` instead of each object's own
  std::uint32_t color = 0xFFFFFFFF;  // 0xAABBGGRR
  float extra = 0;              // pixels added to the line width
  bool dash = false;            // broken line, for selected objects
  bool operator==(const Ink&) const = default;
};

class Canvas {
 public:
  explicit Canvas(render::Gpu& gpu);
  ~Canvas();
  Canvas(const Canvas&) = delete;
  Canvas& operator=(const Canvas&) = delete;

  void upload(Batch& b, const std::vector<draft::Piece>& p, draft::P2 origin, const std::vector<draft::Picture>& pictures = {}, const std::string& folder = "");
  // The same where the graphics card has most of them already: `p` holds only the runs (first piece, how many)
  // of a list of `total` that changed. When the list outgrows the buffer the one run must be all of it.
  void upload(Batch& b, std::size_t total, const std::vector<std::pair<std::size_t, std::size_t>>& runs, const std::vector<draft::Piece>& p,
              draft::P2 origin, const std::vector<draft::Picture>& pictures, const std::string& folder);
  void forgetPictures();                                // read the files again next time
  void begin(int w, int h, std::uint32_t background);   // 0xRRGGBB
  void draw(const Batch& b, const Placement& at, const Ink& ink = {});
  void within(const Batch& area, const Placement& at);  // from here on only draw inside these pieces
  void within() { inside_ = 0; }
  // From here on come things that change with every move of the mouse. What was drawn before them is
  // kept as a picture, and only laid under them again.
  void live() { stills_ = calls_.size(); inside_ = 0; }
  void end();
  WGPUTextureView view() const { return shows_; }
  WGPUTexture picture() const { return shows_ == resolveView_ ? resolve_ : still_; }  // what view() looks at

 private:
  struct Tex { WGPUTexture texture = nullptr; WGPUBindGroup group = nullptr; };
  const Tex& texture(const std::string& file);
  void resize(int w, int h);
  void make();                  // the pipelines, when the first drawing is shown
  struct Call;
  void paint(WGPUTextureView into, std::size_t from, std::size_t to, bool overStill);
  render::Gpu& gpu_;
  WGPURenderPipeline pipe_[3] = {}, picPipe_[2] = {};   // everywhere, inside an area, the area itself
  WGPUBindGroupLayout picLayout_ = nullptr;
  WGPUSampler sampler_ = nullptr;
  std::unordered_map<std::string, Tex> textures_;
  WGPUBindGroupLayout layout_ = nullptr;
  WGPUBindGroup group_ = nullptr;
  WGPUBuffer uniforms_ = nullptr;
  WGPURenderPipeline under_ = nullptr;           // lays the kept picture down
  WGPUBindGroup stillGroup_ = nullptr;
  WGPUTexture color_ = nullptr, resolve_ = nullptr, areas_ = nullptr, still_ = nullptr;
  WGPUTextureView colorView_ = nullptr, resolveView_ = nullptr, areasView_ = nullptr, stillView_ = nullptr, shows_ = nullptr;
  int w_ = 0, h_ = 0;
  // What this frame shows. The picture is only drawn again when that differs from the last one.
  struct Call { const Batch* b; std::uint64_t version; Placement at; Ink ink; std::uint32_t inside; bool area; bool operator==(const Call&) const = default; };
  std::vector<Call> calls_, shown_, kept_;       // shown_: the last picture; kept_: what stillView_ holds
  std::size_t stills_ = std::size_t(-1);
  std::uint32_t background_ = 0, shownBackground_ = 0;
  std::uint32_t inside_ = 0, areaCount_ = 0;
  bool fresh_ = true;
  std::uint64_t versions_ = 0;
};

// The pieces of one space of a drawing, kept up to date as it is edited.
class Scene {
 public:
  bool onPaper = false;         // colours for a white background
  struct Settings {
    std::uint32_t background = 0x212830;
    bool lineweights = false;
    double pixelsPerMm = 3.8;
    double ltscale = 1;
    std::string folder;                // where the drawing is, to find its pictures
    std::vector<std::string> frozen;   // layers off in this view
    bool plotting = false;             // as on paper: no viewport frames, nothing from layers that do not plot
    bool operator==(const Settings&) const = default;
  };
  // Refreshes what changed. `now`: do not wait for the mouse to rest before redoing the detail.
  void update(Canvas& c, const draft::MemDb& db, const std::string& space, const Placement& view, int w, int h, const Settings& s, bool now);
  void invalidate() { cache_.clear(); sent_.clear(); builtChange_ = 0; }
  const Batch& batch() const { return batch_; }
  draft::DisplayOptions options() const { return opt_; }
  std::size_t pieces() const { return batch_.count; }

 private:
  struct Kept { std::uint64_t rev = 0; std::vector<draft::Piece> p; std::vector<draft::Picture> pictures; };
  std::unordered_map<draft::Id, Kept> cache_;
  draft::DisplayOptions opt_;
  draft::Box2 region_;          // everything inside is in the buffer
  bool whole_ = true;
  std::uint64_t builtChange_ = 0, builtTables_ = 0;
  std::set<draft::Id> builtHidden_;
  std::vector<draft::Span> sent_;   // where each object's pieces lie on the graphics card
  Settings settings_;
  double restless_ = 0, lastPixel_ = 0;
  Batch batch_;
};

}  // namespace ak::app
