// Akriti Python scripting: an embedded CPython interpreter with the `akriti` module.
//
// Scripts see the same commands and geometry the command line uses, so anything
// typed can be scripted, and the node editor's Python node runs on the same host.
#pragma once

#include <akriti/document.hpp>

#include <map>
#include <string>
#include <vector>

namespace ak::py {

struct ScriptResult {
  bool ok = true;
  std::string output;  // everything printed
  std::string error;   // traceback when ok is false
};

class ScriptHost {
 public:
  explicit ScriptHost(Document& doc);
  ~ScriptHost();
  ScriptResult runString(const std::string& code, const std::string& filename = "<console>");
  ScriptResult runFile(const std::string& path);
  // Evaluate a script with named inputs; the script sets variables named in `outputs`.
  // Used by the Python node: inputs arrive as Python values, outputs come back as text/ids.
  ScriptResult runNode(const std::string& code, const std::map<std::string, std::string>& inputs,
                       std::map<std::string, std::string>& outputs);
  Document& document() { return doc_; }
  static bool available();

 private:
  Document& doc_;
};

}  // namespace ak::py
