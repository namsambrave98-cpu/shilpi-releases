// Structural mode: what a steel object holds. Numbers only: every shape is made from them.
//
// A steel object is an ordinary Object with `steel` set. It is a member or plate, a bolt
// group, a weld, a joint (a numbered component), a grid or a construction line. What a
// joint makes carries the joint's id and a key, so solving again keeps ids and marks.
// Lengths are mm and angles degrees, world Z up.
#pragma once

#include <akriti/parts/part.hpp>
#include <akriti/types.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <variant>
#include <vector>

namespace ak::steel {

enum class OnPlane { Middle, Left, Right };
enum class Depth { Middle, Front, Behind };
enum class Turn { Front, Top, Back, Below };

// Where the section sits about the line a member was picked along.
struct Position {
  OnPlane plane = OnPlane::Middle;
  double planeOffset = 0;
  Turn rotation = Turn::Top;
  double rotationOffset = 0;
  Depth depth = Depth::Middle;
  double depthOffset = 0;
  bool operator==(const Position&) const = default;
};

struct Series {
  std::string prefix;
  int start = 1;
  bool operator==(const Series&) const = default;
};

struct Mark {
  std::string prefix;
  int number = 0;                  // 0 = never numbered
  std::uint64_t signature = 0;     // what was numbered; another means the mark is out of date
  bool operator==(const Mark&) const = default;
};

// A cut in a part's own list, in model coordinates.
struct Cut {
  int id = 0;
  parts::Cut cut;
  ObjectId owner = kNoObject;      // the joint that made it
  std::string key;                 // its name within that joint
  bool operator==(const Cut&) const = default;
};

struct PartData {
  enum Form { Beam, PlateForm };
  Form form = Beam;
  std::string profile, material = "IS2062", finish, name = "BEAM";
  int klass = 3;
  std::vector<Vec3> points;        // a member: its ends; a polybeam: more; a plate: its corners
  std::vector<double> chamfers;    // a plate corner's chamfer size (0 none), one per point
  Vec3 planeNormal{0, 0, 1};       // the work plane it was made in
  Position position;
  Vec3 startOffset, endOffset;     // x along the member, y and z across
  Series partSeries{"b", 1001}, assemblySeries{"B", 1};
  Mark partMark, assemblyMark;
  std::vector<Cut> cuts;
  std::string type = "Beam";       // Column, Beam, Brace, Plate
  double camber = 0;
  std::map<std::string, std::string> uda;
  bool operator==(const PartData&) const = default;
};

// A Tekla user writes a bolt assembly as "8.8XOX": the grade is what matters here.
inline std::string boltStandard(const std::string& typed) {
  const auto n = typed.size();
  if (n > 3 && typed[0] >= '0' && typed[0] <= '9' && (typed.compare(n - 3, 3, "XOX") == 0 || typed.compare(n - 3, 3, "xox") == 0))
    return "IS1364-" + typed.substr(0, n - 3);
  return typed;
}

// The grades and bolt standards offered. Any other text may be typed: they are labels.
inline const std::vector<std::string>& materialNames() {
  static const std::vector<std::string> all{"IS2062", "E250BR", "E250A", "E350BR", "E450BR", "S235JR", "S275JR", "S355JR", "A36", "A992", "A572-50"};
  return all;
}
inline const std::vector<std::string>& boltStandardNames() {
  static const std::vector<std::string> all{"IS1364-8.8", "IS1364-4.6", "IS1364-10.9", "IS3757-8.8", "IS3757-10.9"};
  return all;
}

struct BoltData {
  ObjectId boltTo = kNoObject;
  std::vector<ObjectId> others;
  Vec3 origin, xDir{1, 0, 0}, normal{0, 0, 1};  // the plane of the group; bolts run along normal
  std::string standard = "IS1364-8.8";
  double size = 20;
  bool site = true, asSubAssembly = false, threadInMaterial = true;
  enum Shape { Array, Circle, List };
  Shape shape = Array;
  std::vector<double> dx{0}, dy{0};  // Array: distances between bolts; List: places
  int count = 4;                     // Circle
  double diameter = 200;             // Circle
  double tolerance = 2;              // hole = size + tolerance
  double extraLength = 0;
  double cutLength = 100;            // how far about its plane the group drills
  double slotX = 0, slotY = 0;       // extra length of a slot
  int slotIn = 0;                    // bit i: the slot goes into the i-th part (0 = boltTo)
  bool bolt = true, washer1 = true, washer2 = false, washer3 = false, nut1 = true, nut2 = false;
  double startDx = 0;                // along x from the origin to the first bolt
  Series partSeries{"", 0};
  bool operator==(const BoltData&) const = default;
};

struct WeldSide {
  int type = 10;                     // Tekla's numbers: 0 none, 10 fillet, 2 square, 3 V, 4 bevel
  double size = 6;
  double length = 0, pitch = 0;      // 0 = all along
  bool operator==(const WeldSide&) const = default;
};
struct WeldData {
  ObjectId main = kNoObject;
  std::vector<ObjectId> others;
  WeldSide above{10, 6}, below{0, 0};
  bool around = false, site = false;
  std::vector<std::pair<Vec3, Vec3>> path;  // where the bead runs
  bool operator==(const WeldData&) const = default;
};

struct JointData {
  int number = 144;
  std::string name;
  std::vector<ObjectId> inputs;      // main part first
  std::vector<Vec3> picks;
  std::map<std::string, std::string> values;  // only what differs from the default
  Vec3 up{0, 0, 1};
  enum State { Ok, Problem, Failed };
  State state = Ok;
  std::vector<std::string> notes;
  bool operator==(const JointData&) const = default;
};

struct GridData {
  std::vector<double> x{0}, y{0}, z{0};  // absolute places
  std::vector<std::string> xNames, yNames, zNames;
  Vec3 origin;
  double angle = 0;
  double extension = 2000;
  bool operator==(const GridData&) const = default;
};

struct ConstructionData {
  Vec3 a, b;
  bool operator==(const ConstructionData&) const = default;
};

struct Entity {
  std::variant<PartData, BoltData, WeldData, JointData, GridData, ConstructionData> data;
  ObjectId owner = kNoObject;        // the joint that made it
  std::string key;                   // its name within that joint
  int phase = 1;
  std::string guid;
  // Worked out by follow(), not saved.
  std::vector<parts::Hole> holes;    // parts: the holes all bolt groups drill, model coordinates
  std::vector<Vec3> boltAt;          // bolt groups: where each bolt's head side begins
  double grip = 0, boltLength = 0;

  template <class T> const T* as() const { return std::get_if<T>(&data); }
  template <class T> T* as() { return std::get_if<T>(&data); }
  bool operator==(const Entity&) const = default;
};
using EntityPtr = std::shared_ptr<const Entity>;

struct NumberingSettings {
  double tolerance = 1.0;            // mm
  std::string separator = "/";
  bool holes = true, name = true, welds = false, bolts = true;
  bool reuseOld = false;
  bool beamOrientation = false, columnOrientation = false;
  bool operator==(const NumberingSettings&) const = default;
};

struct NumberRecord {
  std::string series;                // prefix|start
  int number = 0;
  std::uint64_t form = 0;            // the signature of what carries it
  bool assembly = false;
  bool operator==(const NumberRecord&) const = default;
};

struct DrawingRecord {
  int id = 0;
  char type = 'W';                   // W single part, A assembly, J connection, G general arrangement
  std::string mark, name, title1, title2, title3;
  std::string sheet;                 // "A3"; empty = chosen to fit
  double scale = 0;                  // 0 = chosen to fit
  std::uint64_t madeFrom = 0;
  bool issued = false, locked = false, frozen = false;
  std::string revision;
  std::string view;                  // G: "plan:4000", "elevation:x:1", "3d", "anchor"
  bool operator==(const DrawingRecord&) const = default;
};

struct Project {
  int version = 1;
  NumberingSettings numbering;
  std::vector<NumberRecord> numbers;
  std::vector<DrawingRecord> drawings;
  std::map<std::string, std::string> settings;  // project name, job number, engineer...
  // Saved joint settings used in this model, by "144/name": they travel with the file.
  std::map<std::string, std::map<std::string, std::string>> jointSettings;
  int nextCut = 1;
  bool operator==(const Project&) const = default;
};
using ProjectPtr = std::shared_ptr<const Project>;

}  // namespace ak::steel
