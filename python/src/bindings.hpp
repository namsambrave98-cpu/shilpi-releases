#pragma once
#include <pybind11/pybind11.h>
namespace ak { class Document; }
namespace ak::py {
// Fill the `akriti` module. `current` returns the document scripts act on.
void defineModule(pybind11::module_& m);
void setCurrentDocument(Document* d);
Document& currentDocument();
}  // namespace ak::py
