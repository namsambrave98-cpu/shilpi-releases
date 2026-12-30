// design-studio-cli serve: one file with no window that takes tool calls, a line each, on standard
// input and answers them on standard output. The same messages as the open window's connection.
// It is what a headless slot runs, and any script or program can drive it too.
//
// No person is there to ask, so files are read and written only in the folders named when it
// was started, or anywhere on this computer with --all-files.
#pragma once

#include <akriti/ai/headless.hpp>

#include <iosfwd>
#include <string>
#include <vector>

namespace ak::ai {

struct ServeOptions {
  std::vector<std::string> folders;   // where files may be read and written; none = nowhere
  bool everywhere = false;            // any folder of this computer (full access, as in the window)
  bool mayChange = true;              // false: scripts may only look
};

// A headless file that asks before touching files, as the window does.
class Served : public Headless {
 public:
  bool trusted() const override { return false; }
};

// True when `path` is inside one of `folders`, links followed.
bool insideFolders(const std::string& path, const std::vector<std::string>& folders);
// One tool call, with the files in `folders` approved. Gives the MCP tool result.
json serveCall(ToolBox& box, const ServeOptions& o, const std::string& tool, const json& args, const Caller& caller);
// Until the input ends.
void serve(Host& host, const ServeOptions& o, std::istream& in, std::ostream& out);

}  // namespace ak::ai
