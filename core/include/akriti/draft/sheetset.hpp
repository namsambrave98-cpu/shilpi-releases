// A sheet set: the sheets of a job in order, whichever drawings they lie in.
// Kept as a small text file (.aksheets) beside the drawings.
#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace ak::draft {

struct Sheet {
  std::string number, title;               // "A-101", "Ground floor plan"
  std::string file;                        // the drawing: a full path here, relative to the set in its file
  std::string layout;
  std::string group;                       // a heading in the list, may be empty
  bool plot = true;                        // goes into the PDF of the whole set
  bool operator==(const Sheet&) const = default;
};

class SheetSet {
 public:
  std::string path;                        // the .aksheets file, empty: none is open
  std::string name, about;
  std::string base;                        // drawing that new sheets are copied from
  std::vector<Sheet> sheets;               // those of a group stand together

  static SheetSet& current();              // the one that is open; fields read it
  explicit operator bool() const { return !path.empty(); }
  std::string write() const;
  bool read(const std::string& text, const std::string& path, std::string& why);
  const Sheet* find(const std::string& file, const std::string& layout) const;
  // One of its fields for a sheet: SetNumber, SetTitle, SetName, SetAbout, SetGroup, SetCount.
  std::optional<std::string> field(const std::string& kind, const std::string& file, const std::string& layout) const;
  std::string nextNumber(const std::string& group) const;                 // after the last one: A-103
  bool move(std::size_t at, int by);       // among its own group; past its end the group itself does not change
  void put(Sheet s);                       // after the last of its group
  std::vector<std::string> groups() const; // in order
  std::string list(bool files) const;      // cells for a table: tabs and line ends
};

}  // namespace ak::draft
