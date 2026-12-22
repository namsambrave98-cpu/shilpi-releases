// Akriti drafting: pages of PDF files in a drawing. The converter (tools/dwg) takes a page apart into the same text as a DWG, in inches.
#pragma once

#include <akriti/draft/db.hpp>

#include <optional>
#include <string>
#include <utility>

namespace ak::draft {

// "plan.pdf|3" is the third page of plan.pdf, "plan.pdf" its first. Nothing when it is no PDF.
std::optional<std::pair<std::string, int>> pdfPage(const std::string& path);
std::string pdfPath(const std::string& file, int page);
// Drawing units in an inch of paper.
double unitsPerInch(const Tables& t);

// A page read as objects: texts get the width they have on the page, photos and what shows of them become one picture.
void settlePdf(MemDb& page);

}  // namespace ak::draft
