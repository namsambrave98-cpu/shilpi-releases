#include <akriti/python.hpp>

#include "bindings.hpp"

#include <pybind11/embed.h>
#include <pybind11/stl.h>

#include <fstream>
#include <memory>
#include <mutex>
#include <sstream>

namespace pyb = pybind11;

PYBIND11_EMBEDDED_MODULE(akriti, m) { ak::py::defineModule(m); }

namespace ak::py {

namespace {
std::unique_ptr<pyb::scoped_interpreter> g_interp;
int g_hosts = 0;

// Runs code with stdout and stderr captured into strings.
ScriptResult runCaptured(const std::string& code, const std::string& filename, pyb::dict scope) {
  ScriptResult r;
  pyb::module_ sys = pyb::module_::import("sys");
  pyb::module_ io = pyb::module_::import("io");
  pyb::object out = io.attr("StringIO")();
  pyb::object oldOut = sys.attr("stdout"), oldErr = sys.attr("stderr");
  sys.attr("stdout") = out;
  sys.attr("stderr") = out;
  try {
    pyb::object compiled = pyb::module_::import("builtins").attr("compile")(code, filename, "exec");
    pyb::module_::import("builtins").attr("exec")(compiled, scope);
  } catch (pyb::error_already_set& e) {
    r.ok = false;
    r.error = e.what();
  } catch (const std::exception& e) {
    r.ok = false;
    r.error = e.what();
  }
  sys.attr("stdout") = oldOut;
  sys.attr("stderr") = oldErr;
  r.output = out.attr("getvalue")().cast<std::string>();
  return r;
}
}  // namespace

bool ScriptHost::available() { return true; }

ScriptHost::ScriptHost(Document& doc) : doc_(doc) {
  if (!g_interp) g_interp = std::make_unique<pyb::scoped_interpreter>();
  ++g_hosts;
  setCurrentDocument(&doc_);
}

ScriptHost::~ScriptHost() {
  if (--g_hosts == 0) setCurrentDocument(nullptr);
  // The interpreter lives until the program exits; CPython does not like restarting.
}

ScriptResult ScriptHost::runString(const std::string& code, const std::string& filename) {
  setCurrentDocument(&doc_);
  pyb::dict scope = pyb::module_::import("__main__").attr("__dict__");
  // Every script runs as one undo step.
  Transaction tx(doc_, "Script");
  auto r = runCaptured("import akriti\nimport akriti as ak\n" + code, filename, scope);
  if (!r.ok) tx.cancel();
  return r;
}

ScriptResult ScriptHost::runFile(const std::string& path) {
  std::ifstream f(path);
  if (!f) return {false, "", "cannot open " + path};
  std::ostringstream ss;
  ss << f.rdbuf();
  return runString(ss.str(), path);
}

ScriptResult ScriptHost::runNode(const std::string& code, const std::map<std::string, std::string>& inputs,
                                 std::map<std::string, std::string>& outputs) {
  setCurrentDocument(&doc_);
  pyb::dict scope;
  scope["__builtins__"] = pyb::module_::import("builtins");
  scope["akriti"] = pyb::module_::import("akriti");
  scope["ak"] = scope["akriti"];
  for (auto& [k, v] : inputs) {
    // Numbers arrive as floats, everything else as text.
    try {
      std::size_t used = 0;
      double d = std::stod(v, &used);
      if (used == v.size()) {
        scope[k.c_str()] = d;
        continue;
      }
    } catch (...) {
    }
    scope[k.c_str()] = v;
  }
  auto r = runCaptured(code, "<node>", scope);
  if (r.ok)
    for (auto& [k, val] : outputs)
      if (scope.contains(k.c_str())) val = pyb::str(scope[k.c_str()]).cast<std::string>();
  return r;
}

}  // namespace ak::py
