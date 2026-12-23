// The Model Context Protocol, server side: turns lines from an AI app into tool calls.
//
// Speaks the stateless revision 2026-07-28 and, for older apps, the revisions that
// open with "initialize". Knows nothing about where the tools run.
#pragma once

#include <akriti/ai/tool_list.hpp>

#include <functional>
#include <string>

namespace ak::ai {

struct ClientInfo {
  std::string name, version;
};

class McpServer {
 public:
  struct Hooks {
    std::function<void(const json&)> reply;  // one message to the AI app
    // Start a tool. `id` is the request's own id; answer later with result().
    std::function<void(const json& id, const std::string& tool, const json& args, const ClientInfo&)> call;
    std::function<void(const json& id)> cancel;
  };
  McpServer(std::string version, Hooks hooks) : version_(std::move(version)), hooks_(std::move(hooks)) {}

  void line(const std::string& text);
  // `toolResult` is {"content":[...],"isError":bool}.
  void result(const json& id, json toolResult);

 private:
  void answer(const json& id, json result, bool cacheable = false);
  void error(const json& id, int code, const std::string& message, json data = nullptr);
  json toolsJson() const;
  std::string version_;
  Hooks hooks_;
  ClientInfo legacyClient_;
};

json errorResult(const std::string& text);  // a tool result that says what went wrong

}  // namespace ak::ai
