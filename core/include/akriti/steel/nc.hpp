// Cutting files: DSTV (.nc1) for members and plates, and DXF outlines for plates. One file for
// each part mark, made from the same numbers as the model. The model must be numbered first.
#pragma once

#include <akriti/document.hpp>

#include <string>
#include <vector>

namespace ak::steel {

struct OutputFile {
  std::string name;        // file name without a folder
  std::string mark;
  std::string text;
  int quantity = 1;
};

// Throws when a part to be written has no up to date mark.
std::vector<OutputFile> ncFiles(const Document& doc, const std::vector<ObjectId>& only = {});
std::vector<OutputFile> plateDxfFiles(const Document& doc, const std::vector<ObjectId>& only = {});

}  // namespace ak::steel
