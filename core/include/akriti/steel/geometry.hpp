// From a steel object's numbers to places and shapes: where a member's section sits, the
// parts it is made of, and the light or exact shape in the model.
#pragma once

#include <akriti/parts/part.hpp>
#include <akriti/steel/model.hpp>

#include <TopoDS_Shape.hxx>

#include <optional>
#include <string>
#include <vector>

namespace ak::steel {

struct Placed {
  parts::Part part;          // in its own coordinates
  parts::Frame frame;        // where those sit in the model
};

// The section of a profile name, or nothing. Plate profiles give a flat section.
std::optional<parts::Section> sectionFor(const std::string& profile);
double plateThickness(const std::string& profile);  // 0 when the name gives none

// The axes and origin of one straight run of a member, after position and end offsets.
// x runs along the member, y up the section's height, z across. `length` receives its length.
parts::Frame memberFrame(const PartData& p, std::size_t segment = 0, double* length = nullptr);
// A plate's frame: z is its normal, the origin its first corner, the mid thickness at z = 0.
parts::Frame plateFrame(const PartData& p);

// The part (or parts, for a polybeam) of a member or plate, with its cuts and these holes.
std::vector<Placed> placedParts(const Entity& e);

// The light shape of any steel object, in model coordinates. Null for what is not seen.
TopoDS_Shape displayShape(const Entity& e, int holeSides = 12);
// A steel object's numbers are millimetres whatever unit the model is in. This is its light shape as it
// stands in a model whose unit is `mm` millimetres long.
TopoDS_Shape shownShape(const Entity& e, double mm, int holeSides = 12);
// Above this many parts the screen leaves bolt holes out (they stay in drawings and exports).
inline constexpr std::size_t kHolesDrawnUpTo = 4000;
// The exact shape of a member, plate or bolt group, in model coordinates.
TopoDS_Shape exactShape(const Entity& e);
// How much larger the shape shown is than the one the numbers make, about the origin. Not 1 when the document
// is in another unit than the one the numbers are in, or was copied into millimetres: then go by what is shown.
double shownScale(const Entity& e, const TopoDS_Shape& shown);
// exactShape, brought to the size of what is shown.
TopoDS_Shape exactShape(const Entity& e, const TopoDS_Shape& shown);

double memberLength(const PartData& p);     // along the reference line, after offsets
double cutLength(const Entity& e);          // the piece as sawn: end to end after fittings
double weightOf(const Entity& e);           // kg
double areaOf(const Entity& e);             // painted surface, m2
double plateArea(const PartData& p);        // mm2, of the outline

// Box of the part's light shape in its own axes (member or plate frame).
BBox localBox(const Entity& e);

// Where a bolt group's bolts sit: the point of each on the group's plane.
std::vector<Vec3> boltPositions(const BoltData& b);
// Bolt and nut sizes, mm (ISO), for a diameter.
struct BoltSize {
  double d, pitch, head, flats, nut, washer, washerT;
};
BoltSize boltSize(double diameter);
double stockLength(double needed);          // the next stock bolt length
std::string boltName(const BoltData& b, double length);  // "M20x60"

// "fillet", "V butt"... by the weld's number, and the numbers there are names for.
std::string weldTypeName(int type);
const std::vector<int>& weldTypes();

Color classColor(int klass);

}  // namespace ak::steel
