// Writing files beside the window: the model as it stands now is copied, and the file is made from the copy
// while the person goes on drawing.
#pragma once

#include <akriti/document.hpp>

#include <functional>
#include <memory>
#include <string>

namespace ak::later {

// The model as it is now, selection and all, for another thread to read. Objects never change once they are in a
// document, so they are shared, except for the one thing the window does change in them: the triangles that
// OpenCASCADE keeps inside a shape. Shapes that can hold those get a skeleton of their own over the same surfaces.
std::shared_ptr<Document> copyOf(const Document& doc);

// Writes files from `doc`: beside the window where it takes such work, else here and now. `write` gets the model and
// returns what to say. Returns that, or that it is under way.
std::string write(const Document& doc, const std::string& what, std::function<std::string(const Document&)> write);

// Hands `make` a name beside `path` to write to, and gives the file its real name once it is whole. One that failed
// or was stopped leaves nothing, and an older file of that name as it was.
void whole(const std::string& path, const std::function<void(const std::string& part)>& make);

}  // namespace ak::later
