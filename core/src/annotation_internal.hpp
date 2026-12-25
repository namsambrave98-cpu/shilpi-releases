// Shared by the files that make up annotations (internal to akriti_core).
#pragma once
#include <akriti/annotation.hpp>

namespace ak::annotation {
double unitMm(const Annotation& a, std::string unit);              // mm in one of a style's units
std::string decimal(const Annotation& a, double v, int places);    // zeros and mark as the style has them
LayoutId pageOf(const Document& doc, const Annotation& a);         // the page it lies on; 0 in the model
double areaOf(const Object& o);
const std::string& fileName();
std::optional<Attribute> attributeOf(const std::string& code);
// What %<code>% says now; "####" when it cannot be worked out.
std::string fieldValue(const Document& doc, const Annotation& a, const std::string& code);

// A stretch of a line that looks the same, or two figures over one another when `lower` is not empty.
struct Bit {
  std::string text, lower;
  int look = 0;                      // as TextRun::look
};
bool hasMarkup(const std::string& s);
std::vector<Bit> bits(const std::string& line, int& look);         // `look` goes on from line to line
std::string words(const std::vector<Bit>& line);                   // as plain letters: "5 1/4"
std::string stacked(const std::string& figure);                    // "5 1/4" to "5[[1/4]]"
}  // namespace ak::annotation
