// Akriti core: changing the unit of a file, as Rhino does.
//
// Geometry is kept in the file's unit. Changing the unit either keeps every size
// (1000 mm becomes 1 m: the numbers change) or keeps every number (1000 mm
// becomes 1000 m: the sizes change).
#pragma once

#include <akriti/document.hpp>
#include <akriti/draft/db.hpp>
#include <akriti/types.hpp>

#include <vector>

namespace ak::units {

// Millimetres in one unit of the file.
inline double mm(const Document& doc) { return unitToMm(doc.state().units); }

// Every model-space size in the document times `factor`, about the origin, in one undo step.
// Pages and their details keep their places on paper.
void scaleModel(Document& doc, double factor);
// Only what was not there before: an import arrives in mm and is brought to the file's unit.
void scaleNew(Document& doc, const std::vector<ObjectId>& before, const std::vector<int>& blocksBefore, double factor);
// `to` becomes a copy of `from` in millimetres, the same size, for formats that are written in mm.
void copyInMm(const Document& from, Document& to);

// Change the file's unit, in one undo step. keepSize: scale the model so it stays as large as it was.
void change(Document& doc, LengthUnit to, bool keepSize);

// The drawing's name for a unit ("Meters"), and the unit of a drawing's name ("Millimeters" when it is none of ours).
const char* drawingName(LengthUnit u);
LengthUnit drawingUnit(const std::string& insunits);
// Give a drawing another unit, with everything in it times `factor` (1 = keep the numbers). One undo step.
void changeDrawing(draft::MemDb& db, LengthUnit to, double factor);

}  // namespace ak::units
