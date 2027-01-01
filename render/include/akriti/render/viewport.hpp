// Akriti render: draws a document into an off-screen texture for one viewport.
//
// The same renderer serves the desktop app (the texture is shown in a docked
// panel), snapshots and tests (the pixels are read back). Shaded faces come
// from OpenCASCADE's mesher, edges and curves are drawn as lines sampled to a
// screen-sized tolerance, and picking uses an object/face ID buffer.
#pragma once

#include <set>
#include <akriti/document.hpp>
#include <akriti/lighting.hpp>
#include <akriti/render/camera.hpp>
#include <akriti/render/gpu.hpp>
#include <akriti/render/material_cache.hpp>
#include <akriti/tessellate.hpp>

#include <TopoDS_Shape.hxx>
#include <gp_Trsf.hxx>

#include <cstdint>
#include <map>
#include <tuple>
#include <memory>
#include <optional>
#include <vector>

namespace ak::render {

// Something that draws itself into a view in place of some objects: a mesh being sculpted.
class LiveLayer {
 public:
  virtual ~LiveLayer() = default;
  virtual bool replaces(ObjectId id) const = 0;   // these are not drawn the usual way
  virtual std::uint64_t version() const = 0;      // changes when it looks different
  virtual void draw(Gpu& gpu, WGPURenderPassEncoder pass, WGPUBindGroupLayout frameLayout, WGPUBindGroup frame, const Camera& cam,
                    const Vec3& anchor, int msaa) = 0;
};

// The edges of surfaces and meshes by what they are; the rest of their look is in DisplayOptions.
struct EdgeLook {
  bool smooth = true;                // where faces run on into each other
  bool seams = true;                 // where a closed face meets itself
  bool wires = true;                 // inside a polygon mesh
  int naked = 0;                     // 0 as the other edges, 1 in a colour and width of their own, 2 not shown
  Color nakedColor{230, 0, 200}, manyColor{255, 130, 0};   // the second: more than two faces at an edge
  float nakedWidth = 2;
  bool outline = false;              // where a form turns away from the eye
  Color outlineColor{20, 20, 24};
  float outlineWidth = 1.5f;
  bool operator==(const EdgeLook&) const = default;
};

struct DisplayOptions {
  bool shaded = true;
  bool edges = true;
  bool grid = true;
  bool axes = true;
  bool xray = false;                 // see-through faces
  bool showHidden = false;           // draw hidden objects ghosted, so they can be picked (ShowSelected)
  bool showSelection = true;         // draw selected objects in the selection colour
  bool rendered = false;             // Rendered mode: materials, textures, sun and sky lighting
  bool shadows = true;               // Rendered: sun shadows
  bool groundPlane = true;           // Rendered: a ground under the model that takes shadows
  bool renderedEdges = false;        // Rendered: `edges` counts there too, not only for selected objects
  int fine = 0;                      // Rendered: 1, 2 = smoother meshes of its own, finer the closer they are seen
  int refine = 0;                    // Rendered: a view that stands still is drawn this many times more, a little apart, and evened out
  EdgeLook look;
  bool waitForTextures = true;       // off: small stand-ins until big textures are ready (the app)
  float curvatureRed = 0.02f;         // CurvatureAnalysis: 1 / the radius drawn red (mm)
  float analysisDir[3] = {0, 0, 1};   // Draft angle: the way the mould opens; zebra: across the stripes
  float draftLow = -3, draftHigh = 3; // Draft angle: red below the first, green above the second (degrees)
  float zebraStripes = 14;            // Zebra: stripes from one pole to the other
  int analysis = 0;                  // surface analysis in shaded views: 0 none, 1 zebra stripes, 2 environment map
  // Where the view looks from: the model, a layout's page, or the model through a detail.
  // Layers and objects are shown, coloured and cut as they are there.
  ViewContext view;
  bool hiddenLine = false;           // faces in the background colour, so only edges in front show
  bool hiddenDashed = false;         // with hiddenLine: edges behind faces are drawn dashed
  bool printDisplay = false;         // print colours and widths instead of display ones
  bool displayColors = false;        // print display with display colours: widths only
  float pixelsPerMm = 8;             // print display: pixels for one mm of pen
  bool linetypes = true;             // draw dashes
  double patternScale = 1;           // model mm for one mm of linetype pattern
  double hatchScale = 1;             // model mm for one mm of hatch pattern
  bool sections = true;              // fill and outline what clipping planes cut
  bool grayscale = false;            // print display in black and white
  std::optional<lighting::Sun> sun;  // Rendered: in place of the document's own (animations)
  bool transparent = false;          // no background, to lay over something else
  std::array<float, 4> background{0.78f, 0.79f, 0.80f, 1.0f};
  Color selection{240, 170, 20};
  Color edgeColor{20, 20, 24};
  // The grid's lines, locked objects and the rest of what a display mode sets (Options > Display Modes).
  Color gridMajor{107, 107, 107}, gridMinor{158, 158, 158}, axisX{178, 38, 38}, axisY{38, 140, 38};
  Color lockedColor{160, 160, 160};
  bool curves = true, points = true, lights = true, clippingPlanes = true, isocurves = true;
  float edgeWidth = 1, curveWidth = 1, pointSize = 8;   // pixels
  bool edgesOwnColor = false;        // shaded: edges in each object's colour, not edgeColor
  bool wireOneColor = false;         // wireframe: edges in edgeColor, not each object's
  std::optional<Color> faceColor;    // shaded: every face in this colour
  float ghostOpacity = 0.35f;        // xray: how solid a face is
  int msaa = 4;
  float sharpness = 1;               // below 1: fewer pixels, stretched to the view, to stay smooth while it moves
  bool together = true;              // small objects in a few big draws when there are many; false: one by one
  bool cull = true;                  // leave out what lies wholly beside the view; false: draw it all
  double smallest = 3;               // bolts and welds smaller than this on the screen, px, are left out until
                                     // looked at from closer (not when printing or rendering); 0: all are drawn
  LiveLayer* live = nullptr;
  std::uint64_t liveVersion = 0;
  bool operator==(const DisplayOptions&) const = default;
};

struct OverlayLine {
  Vec3 a, b;
  Color color{0, 0, 0};
  bool operator==(const OverlayLine&) const = default;
};

// What wins when several things lie under the cursor.
enum class PickFirst { Nearest, Edges, Faces };
struct PickHit {
  int vertex = 0;  // of a mesh, 1-based; found by the app, not by the picking picture
  ObjectId id = kNoObject;
  int face = 0;   // 1-based face index in TopExp order, 0 = none
  int edge = 0;   // 1-based edge index, 0 = none
  explicit operator bool() const { return id != kNoObject; }
};

// GPU buffers for every object, shared by all viewports. Rebuilt per object when it changes.
class SceneCache {
 public:
  // Give another cache to share its materials and textures (the material editor's small pictures do).
  explicit SceneCache(Gpu& gpu, const SceneCache* shareMaterials = nullptr);
  SceneCache(Gpu& gpu, std::shared_ptr<MaterialCache> materials);
  ~SceneCache();
  void sync(const Document& doc);
  void clear();

  // Small shapes lie one after another in shared buffers, so that thousands of objects are drawn in a few
  // orders to the graphics. Each has a seat, a number that its vertices carry.
  struct Pool {
    WGPUBuffer vertices = nullptr, seats = nullptr;          // as an entry's own, and the seat of each
    WGPUBuffer indices = nullptr, near = nullptr;            // into the whole pool (32 bits); from the shape's first vertex (16 bits)
    WGPUBuffer edges = nullptr, edgeSeats = nullptr, lengths = nullptr;
    std::uint32_t vertexRoom = 0, indexRoom = 0, edgeRoom = 0;
    std::uint32_t vertexCount = 0, indexCount = 0, edgeCount = 0;
    BBox box;                        // round all that was ever put in; it only grows until they are packed again
    bool tiny = false;               // bolts and welds, which are left out from far away
    double largest = 0;              // the longest diagonal of what was put in
    // What waits to be sent to the graphics.
    std::vector<std::uint8_t> v, e;
    std::vector<std::uint32_t> vs, i, es;
    std::vector<std::uint16_t> n;
    std::vector<float> l;
    ~Pool();
  };
  struct Shared;
  struct Entry {
    const Pool* pool = nullptr;      // the shared buffers it lies in, from these places on; else it has its own
    std::uint32_t seat = 0, vertex0 = 0, index0 = 0, edge0 = 0;
    ObjectId id = 0;
    std::uint64_t revision = 0;
    std::string quality;             // the display quality it was meshed with
    bool ready = false;              // all below is there
    Vec3 origin;                     // where the shape's local origin lies in the model
    BBox box;                        // round all of it; a little too large for a turned one that shares its shape
    std::shared_ptr<const DisplayMesh> kept;   // its lines and points, and its faces unless they are to be read from `of`; see mesh()
    bool faceless = false;           // `kept` is without them
    bool tiny = false;               // a bolt group or a weld: not drawn when too far to be seen
    ObjectPtr of;                    // the object, or member of a block, that it was made from
    // Objects that differ only in where they stand have one shape in the graphics between them.
    std::shared_ptr<const Shared> shared;
    gp_Trsf at;                      // from the place of the first of them to this one's
    float turn[4] = {0, 0, 0, 0};    // the turn in it, as the shaders want it
    void* same = nullptr;            // where they are counted
    ObjectPtr part;                  // a member of a block, drawn for the use of the block `id` belongs to
    bool taken = false;              // a use of a block: its members are drawn instead
    WGPUBuffer vertices = nullptr;   // pos3 normal3 face1 (28 bytes)
    WGPUBuffer indices = nullptr;
    WGPUBuffer edges = nullptr;      // pos3 edge1 (16 bytes)
    bool wholeCurves = false;
    WGPUBuffer lengths = nullptr;    // per segment: distance along the curve at both ends, for dashes
    std::uint32_t vertexCount = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t edgeVertexCount = 0;
    std::uint32_t edgesNoWires = 0;  // the same without the wires of a mesh, where those come last
    bool open = false;               // has naked edges, or edges with more than two faces
    TopoDS_Shape shape;              // what a fine mesh was made from: a copy of the object's shape with triangles of its own
    std::uint32_t pointCount = 0;    // point objects are drawn as small crosses
    // For Rendered views, made when first needed.
    std::vector<std::pair<std::uint32_t, std::uint32_t>> faceRange;  // per face: first index, count
    WGPUBuffer uvs = nullptr;        // the surface's own coordinates 0..1 and mm, two stored sets (32 bytes)
    WGPUBuffer mappingBuf = nullptr;
    WGPUBindGroup mappingGroup = nullptr;
    std::shared_ptr<const ObjectMapping> mapping, uvMapping;
    std::shared_ptr<const std::vector<Decal>> decals;            // and how each of them is laid
    std::vector<std::pair<WGPUBuffer, WGPUBindGroup>> decalGroups;
  };
  struct Shared {
    Entry shape;                     // as the first of them has it, with buffers of its own
    gp_Trsf back;                    // from where that one stands to the shape's own place
    ~Shared();
  };
  // Members of blocks follow the use they belong to, under ids no object has: partId(use, n).
  const std::map<ObjectId, Entry>& entries() const { return entries_; }
  const std::vector<std::unique_ptr<Pool>>& pools() const { return pools_; }
  std::uint32_t seats() const { return seats_; }        // how many were given
  std::size_t seated() const { return seated_; }        // and are still in use
  static ObjectId partId(ObjectId use, std::size_t n) { return (ObjectId(n + 1) << 32) | use | (ObjectId(1) << 63); }
  static ObjectId owner(ObjectId id) { return id >> 63 ? id & 0xffffffffu : id; }
  // The shape of an entry as it stands in the model, triangles and all; for a use of a block, of all its members.
  // Most entries keep only a part of it: the rest is put together here, and the last ones asked for are kept.
  std::shared_ptr<const DisplayMesh> mesh(const Entry& e) const;
  std::shared_ptr<const DisplayMesh> mesh(ObjectId id) const;
  // The same where only its lines and points matter: the triangles may be missing.
  std::shared_ptr<const DisplayMesh> lines(const Entry& e) const { return e.kept ? e.kept : mesh(e); }
  std::size_t sharing() const { return sharing_; }       // how many entries share their shape with others
  // The finer mesh of an entry for Rendered views, no farther than `off` mm from the true surface if that is not too
  // much. It is made beside the window; until it is there, and where it would look no different, the entry itself.
  const Entry& fine(ObjectId key, const Object& o, const Entry& usual, double off, bool wait);
  bool refining() const;                                 // some are being made
  std::uint64_t fineGeneration() const { return fineGeneration_; }   // changes when one has come in
  // The cut faces and outlines to be seen from a view, one entry per object and clipping plane.
  struct Cap {
    ObjectId object = 0;
    ObjectId plane = 0;
    int planeIndex = 0;
    Plane frame;
    const Entry* entry = nullptr;
    bool back = false;
  };
  std::vector<Cap> caps(const Document& doc, const ViewContext& view);
  std::uint64_t triangleCount() const;
  double lastSyncMs() const { return lastSyncMs_; }
  MaterialCache& materials() const { return *materials_; }
  // What a view draws into before its picture is finished. Nothing in it is kept from one picture to
  // the next, so views of the same size share one: these are the biggest things in graphics memory.
  struct Drawing {
    WGPUTexture color = nullptr, depth = nullptr;  // several samples a pixel; no colour with only one
    WGPUTextureView colorView = nullptr, depthView = nullptr;
    ~Drawing();
  };
  std::shared_ptr<Drawing> drawing(std::uint32_t w, std::uint32_t h, int samples);
  // The mapping uniform of an object, and its stored texture coordinates.
  WGPUBindGroup decalGroup(const Entry& e, const Object& o, std::size_t n);
  WGPUBindGroup mappingGroup(const Entry& e, const Object& o);
  WGPUBuffer textureCoordinates(const Entry& e, const Object& o);
  WGPUBuffer noCoordinates(std::uint32_t vertices);  // zeros, for objects that need none

 private:
  void release(Entry& e);
  void show(Entry& e, const ObjectPtr& o, const std::string& quality, bool member, bool again);   // makes what the graphics need of an object; `again`: its triangles too
  void lend(Entry& e, const std::shared_ptr<const Shared>& s);
  void upload(Entry& e, const DisplayMesh& m, bool wholeCurves, bool pooled = true);
  std::shared_ptr<DisplayMesh> whole(const Entry& e) const;
  // Objects with the very same shape, by that shape and how it is shown.
  using ShapeKey = std::tuple<const void*, int, int, bool, std::string>;
  struct Same {
    TopoDS_Shape shape;
    std::size_t uses = 0;
    std::shared_ptr<const Shared> shared;   // once that is worth it
  };
  std::map<ShapeKey, Same> same_;
  std::size_t sharing_ = 0;
  struct Recent {
    std::shared_ptr<const DisplayMesh> mesh;
    std::uint64_t used = 0;
    std::size_t bytes = 0;
  };
  mutable std::map<const Entry*, Recent> recent_;
  mutable std::uint64_t recentClock_ = 0;
  mutable std::size_t recentBytes_ = 0;
  void fill(Entry& e, const DisplayMesh& m, bool wholeCurves, bool share);
  void send();                                          // the pools' new shapes to the graphics
  void pack();                                          // the pools again without the shapes that are gone
  std::vector<std::unique_ptr<Pool>> pools_;
  std::uint32_t seats_ = 0;
  std::size_t seated_ = 0;
  struct Fine {
    std::uint64_t revision = 0;
    int level = 0, asked = 0;        // how fine it is, and how fine it was last wanted; 0: not yet
    bool same = false;               // it would look no different
    Entry entry;
  };
  class Refiner;                     // the thread that makes them
  void takeFine();                   // what is finished
  void put(Fine& f, ObjectId key, int level, std::shared_ptr<const DisplayMesh> m, const TopoDS_Shape& shape);
  std::map<ObjectId, Fine> fine_;
  std::unique_ptr<Refiner> refiner_;
  std::uint64_t fineGeneration_ = 0, fineTriangles_ = 0;
  Gpu& gpu_;
  std::shared_ptr<MaterialCache> materials_;
  std::map<std::tuple<std::uint32_t, std::uint32_t, int>, std::weak_ptr<Drawing>> drawings_;
  WGPUBuffer zeros_ = nullptr;
  std::uint32_t zeroCount_ = 0;
  std::map<ObjectId, Entry> entries_;
  ObjectMap synced_;                      // the objects the entries are of
  const Document* syncedWith_ = nullptr;  // and at which change of it: the same again needs no look
  std::string quality_;   // the file's display quality the meshes were made with
  std::uint64_t syncedAt_ = 0;
  std::map<std::pair<const void*, const void*>, Entry> capEntries_;  // by the region's and outline's own data
  std::vector<TopoDS_Shape> capShapes_;
  double lastSyncMs_ = 0;
};

// A texture of 8 bits a channel (made with CopySrc) as opaque RGBA rows, the top one first.
std::vector<std::uint8_t> readPicture(Gpu& gpu, WGPUTexture tex, int w, int h, bool bgra);

class ViewportRenderer {
 public:
  // How many objects and groups of small ones the last picture or pick left out as lying beside it.
  std::size_t leftOut() const { return leftOut_; }
  ViewportRenderer(Gpu& gpu, SceneCache& cache);
  ~ViewportRenderer();
  ViewportRenderer(const ViewportRenderer&) = delete;
  ViewportRenderer& operator=(const ViewportRenderer&) = delete;

  void resize(std::uint32_t w, std::uint32_t h);
  // For a picture `k` times the size on screen: the grid keeps the spacing seen there.
  void pictureScale(double k) { pictureScale_ = k; }
  std::uint32_t width() const { return w_; }
  std::uint32_t height() const { return h_; }

  // Draws only when something to be seen differs from the last picture; returns whether it drew.
  bool render(const Document& doc, const Camera& cam, const DisplayOptions& opt,
              const std::vector<OverlayLine>& overlay = {});
  WGPUTextureView colorView() const { return resolveView_; }
  WGPUTexture colorTexture() const { return resolve_; }
  // The colour texture can be larger than the viewport (it grows in steps so window
  // resizing does not reallocate every frame); show only this part of it.
  float uvRight() const { return tw_ ? float(dw_) / float(tw_) : 1.f; }
  float uvBottom() const { return th_ ? float(dh_) / float(th_) : 1.f; }

  // RGBA8 pixels of the last render, top row first.
  // Get the shaders ready on another thread, so that no view has to wait for them later.
  void warmUp(int msaa = 4);
  bool warming() const;
  bool materialsReady(int msaa = 4);  // false: they are being made
  std::vector<std::uint8_t> readPixels();
  // The picture is still getting better: draw again, nothing else needed (DisplayOptions::fine and refine).
  bool refining() const { return moreToCome_; }
  int samples() const { return samples_; }   // how many more pictures the one on show is made of
  // What is under a pixel (searching `radius` pixels around it); renders the ID pass on demand.
  // edgesFirst: any edge or curve within the radius wins over the face under the cursor.
  PickHit pick(const Document& doc, const Camera& cam, int x, int y, int radius = 4, PickFirst first = PickFirst::Nearest);
  // Every object with any pixel inside the rectangle.
  std::vector<ObjectId> pickRect(const Document& doc, const Camera& cam, int x0, int y0, int x1, int y1);

 private:
  void createPipelines();
  bool realReady_ = true;            // the material shaders are there
  std::optional<std::pair<std::uint64_t, bool>> ownReal_;  // at this change of the document: does an object ask for Rendered itself
  void createTargets();
  WGPUBindGroup frameGroup(WGPUTextureView shadows);
  void releaseTargets();
  void writeObjectUniforms(const Document& doc, const Camera& cam, const DisplayOptions& opt,
                           bool pick = false);
  void drawScene(WGPURenderPassEncoder pass, bool pickPass, const DisplayOptions& opt);
  bool beside(const BBox& box) const;          // wholly to one side of the picture being drawn
  Mat4 sides_{};                               // that picture's view and projection, and what they are about
  Vec3 sidesFrom_;
  std::size_t leftOut_ = 0;
  bool tooSmall(const BBox& box, double size, double px) const;
  void bindObject(WGPURenderPassEncoder pass, std::size_t slot);
  // Offsets are measured from a point that follows the camera's target only when it has gone far, so that
  // moving the view leaves what is written for each object as it is.
  Vec3 anchor_;
  double pictureScale_ = 1;
  void placeAnchor(const Camera& cam);
  struct Written {
    const Document* doc = nullptr;
    std::uint64_t change = 0;
    Vec3 anchor;
    DisplayOptions opt;
    bool real = false, faces = false, edges = false;
    bool operator==(const Written&) const = default;
  };
  std::optional<Written> written_;             // what the slots hold, where a turn of the camera does not change them
  std::vector<const SceneCache::Entry*> drawn_;  // per draw slot
  std::vector<std::uint32_t> own_;             // per draw slot: its place in the uniforms, for what is drawn by itself
  std::size_t firstLevel_ = 0;                 // the first slot that is not to lie under the others
  bool manyFaces_ = false, manyEdges_ = false;  // draw small objects together
  // Those that share a shape: drawn as often as there are of them, from this place on in the list of their seats.
  struct Group {
    const SceneCache::Entry* shape = nullptr;
    std::uint32_t first = 0, count = 0;
    bool tiny = false, held = false;  // bolts or welds; one of them is picked
    BBox where;                       // round all of them
    double largest = 0;
  };
  std::vector<Group> groups_;
  std::set<const SceneCache::Pool*> held_;  // pools of small things with a picked one in them
  WGPUBuffer groupSeats_ = nullptr;
  std::uint64_t groupSeatsSize_ = 0;
  WGPUBuffer rowsBuf_ = nullptr, seatsBuf_ = nullptr;
  std::uint64_t rowsSize_ = 0, seatsSize_ = 0;
  WGPUBindGroup rowsGroup_ = nullptr;
  void renderIds(const Document& doc, const Camera& cam);
  // Edges as strips of triangles: any width, dashed. `hidden` draws what lies behind faces.
  void drawWide(WGPURenderPassEncoder pass, const SceneCache::Entry& e, std::size_t slot, bool hidden);
  ViewContext pickView_;                       // what the last render looked at, for picking
  bool pickSections_ = true;
  std::vector<std::uint32_t> readIds(int x0, int y0, int w, int h);
  void gridLines(const Camera& cam, const DisplayOptions& opt, std::vector<float>& out) const;

  // What the last picture was made from. The same again needs no drawing.
  struct Seen {
    const Document* doc = nullptr;
    std::uint64_t change = 0, textures = 0, fine = 0;
    std::uint32_t w = 0, h = 0;
    bool real = false;
    Camera cam;
    DisplayOptions opt;
    std::vector<OverlayLine> overlay;
    bool operator==(const Seen&) const = default;
  };
  std::optional<Seen> seen_;
  struct Picked {
    const Document* doc = nullptr;
    std::uint64_t change = 0;
    Camera cam;
    ViewContext view;
    bool sections = true, showHidden = false;
    std::uint32_t w = 0, h = 0;
    bool operator==(const Picked&) const = default;
  };
  std::optional<Picked> picked_;   // what the picture of numbers is of
  std::vector<ObjectId> pickSlots_;  // and whose numbers they are
  void pickTargets();              // made when something is first picked
  void shadowMap();                // made when a view first shows shadows
  struct ShadowOf {
    const Document* doc = nullptr;
    std::uint64_t change = 0, textures = 0, fine = 0;
    Vec3 sun, target;
    ViewContext view;
    bool operator==(const ShadowOf&) const = default;
  };
  std::optional<ShadowOf> shadowOf_;  // what the shadow map holds

  // A still view of Rendered is drawn again and again, each time moved by less than a pixel and with the sun a little
  // to the side, and the average is shown: lines and highlights without steps, shadows with soft edges.
  bool drawPicture(const Document& doc, const Camera& cam, const DisplayOptions& opt, const std::vector<OverlayLine>& overlay, int sample);
  void average(int sample);
  int samples_ = 0;                  // in the picture shown; 0: only the first, plain one
  bool moreToCome_ = false;
  WGPUTexture sampleTex_ = nullptr, sumTex_ = nullptr;
  WGPUTextureView sampleView_ = nullptr, sumView_ = nullptr;
  WGPUBindGroup firstGroup_ = nullptr, sampleGroup_ = nullptr, sumGroup_ = nullptr;
  void averageTargets();
  void releaseAverage();

  Gpu& gpu_;
  SceneCache& cache_;
  std::uint32_t w_ = 0, h_ = 0;    // viewport size in pixels
  std::uint32_t dw_ = 0, dh_ = 0;  // the part of the texture drawn into: the same, or less while moving
  std::uint32_t tw_ = 0, th_ = 0;  // allocated texture size
  int msaa_ = 4;
  std::vector<WGPUTextureView> retiredViews_;  // kept alive: UI layers may cache bind groups by view handle

  std::shared_ptr<SceneCache::Drawing> drawing_;
  WGPUTexture resolve_ = nullptr, ids_ = nullptr, idDepth_ = nullptr;
  WGPUTextureView resolveView_ = nullptr, idsView_ = nullptr, idDepthView_ = nullptr;

  std::shared_ptr<Pipelines> pipes_;
  // Sun shadow map and the ground plane (Rendered mode).
  WGPUTexture shadowTex_ = nullptr, dummyDepth_ = nullptr;
  WGPUTextureView shadowView_ = nullptr, dummyDepthView_ = nullptr;
  WGPUSampler shadowSampler_ = nullptr;
  WGPUBindGroup shadowFrameGroup_ = nullptr;
  WGPUBuffer groundVerts_ = nullptr, groundIdx_ = nullptr;
  BBox groundBox_;
  std::size_t groundSlot_ = 0;
  bool groundOn_ = false;
  // What to draw in Rendered views: a run of faces of one object with one material.
  struct Draw {
    std::size_t slot = 0;
    std::uint32_t first = 0, count = 0;
    WGPUBindGroup material = nullptr, mapping = nullptr;
    WGPUBuffer uvs = nullptr;
    bool glass = false;
    bool casts = true;                 // throws a shadow
    double distance = 0;
  };
  std::vector<Draw> draws_;
  void addDraws(const Document& doc, const Camera& cam, const Object& o, const SceneCache::Entry& e, std::size_t slot);
  enum class Look { View, None, Clear, Plain, Real };  // per draw slot: as the view, or the object's own mode
  std::vector<Look> looks_;
  std::vector<bool> ghost_;  // per draw slot: a hidden object drawn as edges for picking
  bool lastShowHidden_ = false;
  struct SlotLine {
    float width = 1;          // pixels
    bool wide = false;        // needs drawWide
    bool picked = false;      // a selected object
    bool edges = false;       // its edges are to be seen
    std::uint32_t edgeCount = 0;  // so many ends of segments: without the wires where those are not wanted
    bool facesMany = false, edgesMany = false;  // drawn with the others
  };
  std::vector<SlotLine> lines_;                // per draw slot
  struct CapSlot {
    const SceneCache::Entry* entry;
    std::size_t slot;
    bool fill, outline;
  };
  std::vector<CapSlot> capSlots_;
  WGPUBuffer frameBuf_ = nullptr, objectBuf_ = nullptr, overlayBuf_ = nullptr;
  std::uint64_t objectBufSize_ = 0, overlayBufSize_ = 0;
  WGPUBindGroup frameGroup_ = nullptr, objectGroup_ = nullptr;
  std::vector<ObjectId> slotToId_;  // pick slot (1-based) -> object id
};

}  // namespace ak::render
