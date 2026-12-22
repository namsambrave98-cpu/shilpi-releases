// The `akriti` extension module for plain Python (pip-style use, Jupyter, batch jobs).
#include "bindings.hpp"

PYBIND11_MODULE(akriti, m) { ak::py::defineModule(m); }
