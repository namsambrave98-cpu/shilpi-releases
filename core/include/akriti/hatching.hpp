// Akriti core: hatches. A hatch keeps the flat region it fills, so the pattern can be drawn
// again when the hatch is moved, stretched or given another pattern.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ak::hatching {

// Faces from closed flat curves: curves inside others are holes, curves inside those are filled again.
std::vector<TopoDS_Shape> region(const std::vector<TopoDS_Shape>& closedCurves);
// The areas that curves crossing one another cut their plane into (each a face, islands as holes).
std::vector<TopoDS_Shape> cells(const std::vector<TopoDS_Shape>& curves, const Plane& hint);
// The cell a point is in, with what lies inside it left out; null when it is outside them all.
std::optional<std::size_t> cellAt(const std::vector<TopoDS_Shape>& cells, const Vec3& p, const Plane& hint);
TopoDS_Shape joined(const std::vector<TopoDS_Shape>& faces);

// Pattern names a document can use, with "Solid" first.
std::vector<std::string> patterns(const Document& doc);
// The pattern of that name, any case, also by the names Akriti used before; throws when there is none.
const HatchPattern& pattern(const Document& doc, const std::string& name);

// The object's shape: the face itself for Solid, else the pattern's lines.
TopoDS_Shape build(const HatchPattern& p, const HatchFill& f);
// A new hatch object (not added to the document).
Object make(const Document& doc, const TopoDS_Shape& region, const std::string& pattern, double scale, double angle,
            const Vec3& base, const Plane& cplane, std::optional<Color> background = {});
// Draw a hatch again after its fill changed.
void rebuild(const Document& doc, Object& hatch);
// Move a hatch's region: `shape` maps the faces, `point` the pattern's base.
void map(const Document& doc, Object& hatch, const std::function<TopoDS_Shape(const TopoDS_Shape&)>& shape,
         const std::function<Vec3(const Vec3&)>& point);
bool isHatch(const Object& o);

}  // namespace ak::hatching
