// Runs a small JavaScript program with no access to files, the network or other programs:
// all it can reach are the functions given to it.
#pragma once

#include <functional>
#include <string>

namespace ak::ai {

struct JsLimits {
  double seconds = 0;                       // 0 = none
  std::size_t memory = std::size_t(256) << 20;
  std::function<double()> waited;           // seconds that do not count, such as an engine starting; asked when the time is up
};

struct JsResult {
  bool ok = false;
  std::string value;                        // the program's result as JSON; empty for nothing
  std::string error;                        // "TypeError: ... (line 3)"
};

// A call from the program: a name and its arguments as JSON, and the answer as JSON ("" for nothing).
// A std::exception becomes an error the program can catch. JsStop ends the program there and then.
using JsNative = std::function<std::string(const std::string& name, const std::string& args)>;
struct JsStop {};

// `prelude` runs first and sees the native function as __n(name, argsJson); it should delete it.
// The result is what the program returns, or else the value of its last statement.
JsResult runJs(const std::string& code, const std::string& prelude, const JsNative& native, const JsLimits& limits = {});

}  // namespace ak::ai
