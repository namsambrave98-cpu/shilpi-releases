// The BIM library (library/, installed as a folder of packs and models) as a list to search, and one
// item of it put into the project that is open in Lapin. Only that item goes in, so files stay small.
#pragma once

#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

struct LibraryItem {
  enum class Kind { Type, Model, Profile };
  Kind kind = Kind::Type;
  std::string name;
  std::string category;  // the pack's title, or "Furniture: " and the model's category
  std::string detail;    // a model's size; empty otherwise
  std::string file;      // the pack or the model, in the library's folder
  std::string key;       // a type's ref in its pack; a model's or profile's name
};

// Everything in the library at `folder` (UTF-8). A file that cannot be read is left out.
std::vector<LibraryItem> libraryItems(const std::string& folder);

// Whether every word of `search` is in the item's name or category, whatever the letters' case.
bool libraryMatches(const LibraryItem& item, const std::string& search);

struct LibraryAdded {
  bool placing = false;  // Lapin's window was asked to start the tool that places it
  std::string said;      // what to tell the person
  std::string typeId;    // the type made or found; empty for a steel section
};

// Puts the item into the engine's open project (again uses the one there) and asks Lapin's window to
// start its placing tool. An add-on without that (lapin-addon/patches) only gets the item put in.
// Throws std::runtime_error when the item cannot be put in.
LibraryAdded addFromLibrary(LapinEngine& lapin, const std::string& folder, const LibraryItem& item);

}  // namespace ak::link
