// Several PDF files as one, page after page: how sheets from 2D, 3D and BIM end up in one file.
// Made for the PDFs Design Studio and Lapin write (a plain table of objects, no object streams, not
// encrypted). Pages are copied as they are, so sizes and line widths stay.
#pragma once

#include <string>
#include <vector>

namespace ak::pdf {

struct Part {
  std::string bytes;   // a whole PDF file
  std::string title;   // its name in the list of pages; empty = no entry
};

// Throws std::runtime_error saying which part cannot be read and why.
std::string join(const std::vector<Part>& parts);

struct Size {
  double width = 0, height = 0;   // points
};
// The size of every page, in order. Throws like join().
std::vector<Size> pageSizes(const std::string& pdf);

}  // namespace ak::pdf
