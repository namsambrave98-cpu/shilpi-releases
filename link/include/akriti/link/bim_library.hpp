// The BIM library (library/, installed as a folder of packs and models) put into the project that is open
// in Lapin, so that its items are in each tool's own type list. The types and steel sections are small
// and all go in; the furniture models are large, so Lapin's window lists them and brings one in only
// when it is picked (lapin-addon/patches).
#pragma once

#include <akriti/link/lapin.hpp>

#include <string>
#include <vector>

namespace ak::link {

struct LibraryLoaded {
  int types = 0;     // types this call added
  int profiles = 0;  // steel sections this call added
  std::vector<std::string> failed;  // packs that could not be put in, as "file: why"
};

// Adds what the library at `folder` (UTF-8) has and the open project does not, as one undo step: a type
// or a section already there by name is left as it is. Tells the window where the furniture models are;
// an empty folder (no library) tells it there are none. An add-on without that call only gets the types.
LibraryLoaded loadLibrary(LapinEngine& lapin, const std::string& folder);

}  // namespace ak::link
