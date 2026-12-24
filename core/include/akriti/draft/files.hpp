// Akriti drafting: whole drawing files, without a window. DWG and DXF go through the
// converter akriti-dwg that sits next to the program.
#pragma once

#include <akriti/draft/db.hpp>

#include <string>

namespace ak::draft {

bool isDrawingFile(const std::string& path);   // .dwg .dxf .akd
// Replaces everything in `db`. False with a reason in `notes`; true may leave remarks there.
// `original`: when given, a private copy of a DWG or DXF is kept and its place written here, for
// writeDrawingFile to build on, so that what Akriti does not show stays in the file.
bool readDrawingFile(const std::string& path, MemDb& db, std::string& notes, std::string* original = nullptr);
bool writeDrawingFile(const std::string& path, const MemDb& db, std::string& notes, const std::string& original = "");
// An empty metric drawing with the usual line types, text style and two layouts.
void blankDrawing(MemDb& db);
bool dwgReady();                               // the converter is there

}  // namespace ak::draft
