// Sculpt: one mesh being worked on with brushes. The session owns the triangles while it lasts: it
// answers where a ray meets them, moves them under the brush, adds and takes away triangles where
// the brush works (Sculptris Pro), keeps its own undo, and hands out the surface in small pieces so
// that only what changed is sent to the graphics again.
#pragma once

#include <akriti/sculpt/trimesh.hpp>

#include <functional>

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace ak::sculpt {

enum class Brush {
  Standard, Clay, ClayBuildup, Move, SnakeHook, Inflate, Pinch, Crease, DamStandard,
  Flatten, HPolish, TrimDynamic, Layer, Nudge, Smooth, Mask, PaintGroup,
  ClayStrips, Scrape, Fill, ScrapePlanes, ElasticMove, MoveTopological, Blob, Magnify, Twist, Relax, Morph,
  Count
};
const char* brushName(Brush b);
const char* brushHelp(Brush b);
// Brushes that take hold of what is under the first stamp and follow the pull (Dab::drag, from where the
// stroke began): Move, ElasticMove, MoveTopological, Twist.
bool grabs(Brush b);

// How a brush's strength runs from its middle to its rim.
enum class Falloff { Smooth, Sphere, Root, Sharp, Linear, Constant, Own, Count };
const char* falloffName(Falloff f);
// The curve at x (distance over radius, 0..1). `own`: its height at 0, 1/4, 1/2, 3/4 and the rim.
float falloffAt(Falloff f, const std::array<float, 5>& own, float x);

// What can be set for each brush, beside its size and strength.
struct BrushFeel {
  Falloff falloff = Falloff::Smooth;
  std::array<float, 5> own{1, 0.85f, 0.5f, 0.15f, 0};
  bool accumulate = true;      // off: a stroke goes no farther than one stamp does, however often it crosses
  bool byPart = false;         // only the loose part where the stroke began
  bool byGroup = false;        // only the polygroup where the stroke began
  bool byRim = false;          // open edges are held, and the ring next to them by half
  bool byReach = false;        // only what the brush reaches along the surface
  float planeOffset = 0;       // the levelling brushes' plane, raised or lowered, in radii
  bool operator==(const BrushFeel&) const = default;
};

// A brush's settings kept under a name. size is the radius on screen.
struct BrushPreset {
  std::string name;
  Brush brush = Brush::Standard;
  float size = 60, intensity = 0.25f, focal = 0;
  BrushFeel feel;
};
std::string writePreset(const BrushPreset& p);                 // one line
bool readPreset(const std::string& line, BrushPreset& out);    // false: not such a line

// A small picture of what a brush does: one stroke of it on a test patch, seen from a little above.
// RGBA, size * size, clear round the patch. Made on the spot, so no pictures are shipped.
std::vector<std::uint8_t> brushPicture(Brush b, int size);

// The brushes grouped as the tool column shows them, and the four kinds they come in, a colour each:
// those that add, those that level, those that move and those that mask.
struct BrushFamily {
  std::string name;
  std::vector<Brush> brushes;
};
const std::vector<BrushFamily>& brushFamilies();
enum class BrushKind { Add, Level, Move, Mask };
BrushKind brushKind(Brush b);
std::array<std::uint8_t, 3> brushKindColour(BrushKind k);
// The brush's icon: a small grey clay form with the stroke on it in the colour of its kind.
std::vector<std::uint8_t> brushIcon(Brush b, int size);

// A grey picture that shapes a brush stamp.
struct Alpha {
  std::string name;
  int size = 0;
  std::vector<float> px;                       // size * size, 0..1
  float sample(float u, float v) const;        // u, v in -1..1; 0 outside
};
const std::vector<Alpha>& builtInAlphas();     // made by formulas, ours
Alpha alphaFromGrey(const std::string& name, int w, int h, const unsigned char* grey);

struct BrushSettings {
  Brush brush = Brush::Standard;
  float radius = 1;            // in model units
  float intensity = 0.25f;     // Z intensity, 0..1
  float focalShift = 0;        // -100 (broad, flat) .. 100 (sharp point)
  bool subtract = false;       // ZSub
  bool frontOnly = true;       // leave the far side of thin parts alone
  const Alpha* alpha = nullptr;
  int group = 0;               // PaintGroup: the group to paint; 0: a new one for each stroke
  BrushFeel feel;
  // The stroke works on the polygroup it began on, and what it moves cannot pass through the others: it
  // stops a little before them (`gap`, model units; 0: a fifth of a face) and goes on along them.
  bool wrap = false;
  float gap = 0;
};

// What a box or a lasso drawn on the screen takes. `project` gives a point's place on the screen in the
// units of `shape`, and false for a point behind the eye.
struct ScreenArea {
  std::vector<std::array<float, 2>> shape;     // the corners in order; a box has four
  std::function<bool(const V3&, float&, float&)> project;
  V3 eye, view;                                // view: towards the eye, used when not in perspective
  bool perspective = false;
  bool frontOnly = false;                      // only what is turned towards the eye
  bool contains(float x, float y) const;
};

struct Symmetry {
  bool x = false, y = false, z = false;
  int radial = 1;              // copies round the axis
  int radialAxis = 2;
  V3 centre;
  bool operator==(const Symmetry&) const = default;
};

// Sculptris Pro: the triangles under the brush are kept at this edge length.
struct Detail {
  bool on = false;
  float edge = 0;              // model units
};

// One stamp of the brush.
struct Dab {
  V3 centre;                   // on the surface
  V3 view;                     // towards the eye
  V3 drag;                     // Move: from where the stroke began; SnakeHook, Nudge: since the last stamp
  V3 up{0, 0, 1};              // which way an alpha's top points, on screen
  float angle = 0;             // the alpha is turned by this (radians)
  float strength = 1;          // pen pressure
  float radiusScale = 1;
};

struct Hit {
  V3 point, normal;
  float t = 1e30f;
  int face = -1;
};

// A change to the whole form (Session::deform). amount: -1..1.
enum class Form { Smooth, Relax, Inflate, Polish, PolishByFeatures, Sharpen, Noise, Bend, Twist, Taper, Stretch, Count };
struct FormChange {
  Form form = Form::Smooth;
  float amount = 0;
  int axis = 2;                    // Bend, Twist, Taper, Stretch
  float size = 0;                  // Noise: how far apart its features are; 0: a twentieth of the form
  const Alpha* alpha = nullptr;    // Noise: tiled over the surface instead of the noise
};

const char* formName(Form f);

struct GroupInfo {
  int group = 0;               // 0: the faces in no polygroup
  std::string name;            // as given; empty: none
  std::size_t faces = 0, shown = 0;
};
// The soft colour a polygroup has in the view, 0..1 each.
std::array<float, 3> groupColour(int group);

struct LayerInfo {
  std::string name;
  float strength = 1;
  bool recording = false;
};

class Session {
 public:
  explicit Session(const TriMesh& m);
  ~Session();
  Session(const Session&) = delete;
  Session& operator=(const Session&) = delete;

  bool raycast(const V3& origin, const V3& dir, Hit& hit) const;
  V3 normalAt(const V3& p, float radius, const V3& view) const;  // of the surface round a place

  void beginStroke(const BrushSettings& s, const Symmetry& sym, const Detail& detail);
  void dab(const Dab& d);
  void endStroke();
  bool stroking() const;

  bool undo();
  bool redo();
  std::size_t undoDepth() const;
  std::size_t redoDepth() const;
  std::size_t steps() const;                   // that lie behind, with those undo has let go for want of memory
  std::uint64_t edits() const;                 // goes up with every step, undo and redo
  std::uint64_t made() const;                  // only with new steps
  // The points of the finest mesh placed anew, by somebody else: the mask holds nothing back, and levels,
  // groups and layers stay. One undo step, or three when a coarser level is being worked on. False: not as
  // many points as there are (then replace() has to do).
  bool movePoints(const std::vector<V3>& finest);

  TriMesh mesh() const;                        // without gaps
  void replace(const TriMesh& m);              // a whole-mesh tool's result, as one undo step

  // ---- subdivision levels (ZBrush's SDiv). Each of these is an undo step. While there is more than one
  // level the faces stay as they are: Sculptris Pro rests, and replace() lets the levels go.
  int level() const;                           // 1: the coarsest
  int levels() const;
  bool divide(bool smooth = true);             // a finer level above; false: not on the highest level, or too many faces
  bool goTo(int level);                        // detail comes back when going up, riding on what changed below
  bool deleteLower();                          // this level becomes the coarsest
  bool deleteHigher();                         // this level becomes the finest
  TriMesh finest() const;                      // the mesh at its highest level
  // A new coarse mesh of the same form; it is divided again as far as needed and takes the old detail.
  void replaceAndRelevel(const TriMesh& base);
  // While no triangles were added or taken away, point i is point i of the mesh it began with.
  bool sameTopology() const;
  bool changed() const;
  const std::vector<V3>& positions() const;

  std::size_t bytes() const;                   // memory held, undo included
  std::size_t triangles() const;
  std::size_t points() const;
  Box3 box() const;
  double surfaceArea() const;
  float meanEdge() const;                      // roughly, from a sample

  // ---- the mask
  void fillMask(float value);
  void invertMask();
  void blurTheMask(bool sharpen);
  void maskArea(const ScreenArea& area, float value);    // box or lasso
  void growMask();
  void shrinkMask();
  void maskByCavity();                                   // hollows held, the deeper the more
  void maskBySmoothness();                               // flat places held, edges and bumps free
  void maskByLines(bool border, bool groups, bool creases);  // added to what is held already

  // ---- hiding. Hidden faces are not drawn, hit by rays or touched by brushes; they are still part of
  // the mesh, and a whole-mesh tool (replace) shows everything again. Each is an undo step, and false
  // or 0 means nothing changed. Nothing hides the whole mesh: what would do so does nothing.
  std::size_t hiddenTriangles() const;
  bool hideArea(const ScreenArea& area, bool inside);    // inside: hide what is in it; else show only that
  bool showAll();
  bool invertVisible();
  bool growVisible();
  bool shrinkVisible();
  bool hideGroup(int group, bool keepOnly);
  std::size_t shownInArea(const ScreenArea& area) const; // shown faces the area takes              // hide the group, or everything else
  std::size_t deleteHidden();                            // not while there are levels

  // ---- polygroups, on the visible faces
  int groupOf(int face) const;
  int groupMasked();                                     // the held faces become a group, and are freed
  int groupVisible();                                    // all that is shown becomes one group
  int autoGroups();                                      // one for each loose part; how many
  int groupsByNormals(float angle);                      // faces that run on within `angle` degrees
  int groupsByCreases();                                 // the areas that creases and open edges bound
  std::vector<GroupInfo> groups() const;                 // in order, those made but still without faces too
  int newGroup(const std::string& name = {});            // one without faces yet, to be painted
  void nameGroup(int group, const std::string& name);    // no undo step by itself
  // Every polygroup anew, by somebody else: one for each triangle of finest(), and the names. One undo step,
  // or three when a coarser level is being worked on. False: not as many triangles as there are.
  bool setGroups(const std::vector<std::uint16_t>& ofFinest, const std::map<int, std::string>& names);
  std::size_t mergeGroups(const std::vector<int>& from, int into);  // hidden faces too; how many changed
  bool showGroup(int group, bool on);
  int looseParts() const;
  // A group's points that lie inside the closed parts of others come out to `gap` above them, so that it
  // rests on them. How many points moved. Where that does not get it clear nothing is changed, and `left`
  // says how many faces would still cut through something.
  std::size_t liftClear(int group, float gap = 0, std::size_t* left = nullptr);

  // ---- creases, on the visible faces; how many sides of faces changed
  std::size_t creaseByAngle(float angle);
  std::size_t creaseGroupBorders();
  std::size_t uncreaseAll();

  // ---- the whole form: every shown point, less as it is masked. Each call is one undo step.
  bool deform(const FormChange& c);
  // The move gizmo. m is the matrix since the drag began, three rows of four.
  bool beginTransform();
  void transform(const std::array<float, 12>& m);
  void endTransform();
  // The surface takes the shape of `source` where that lies within `distance`.
  bool projectFrom(const TriMesh& source, float distance);
  V3 freeCentre() const;            // the middle of what the gizmo moves

  // ---- morph target: a shape of the same faces to switch to, or to brush back towards (Brush::Morph)
  void storeMorph();
  bool hasMorph() const;
  bool switchMorph();
  void deleteMorph();

  // ---- layers: changes kept apart, each with a strength. A new one records until it is stopped; while it
  // records, its strength stays at 1. They and the morph target stand on the faces they were made on, and
  // are dropped when those change (takeNote then says so).
  std::vector<LayerInfo> layers() const;
  int addLayer(const std::string& name);
  void stopRecording();
  bool recordLayer(int i);
  bool setLayerStrength(int i, float strength);
  bool deleteLayer(int i);          // and what it did
  bool bakeLayer(int i);            // forget the layer, keep the shape
  std::string takeNote();

  // ---- drawing: the surface in pieces
  struct Piece {
    // position, normal, and group * 4 + 1 + mask: 7 floats a point
    std::vector<float> verts;
    std::vector<std::uint32_t> faces, lines, creases;
  };
  std::size_t pieces() const;
  std::uint64_t pieceVersion(std::size_t i) const;   // goes up when the piece looks different
  std::uint64_t layout() const;                      // goes up when the pieces were cut anew
  void fillPiece(std::size_t i, Piece& out, bool lines) const;

 private:
  struct Impl;
  std::unique_ptr<Impl> d_;
};

}  // namespace ak::sculpt
