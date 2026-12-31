#include <akriti/ai/mcp.hpp>

#include <algorithm>

namespace ak::ai {

namespace {
constexpr const char* kModern = "2026-07-28";
const std::vector<std::string> kLegacy{"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};
constexpr const char* kVersionKey = "io.modelcontextprotocol/protocolVersion";
constexpr const char* kClientKey = "io.modelcontextprotocol/clientInfo";
constexpr const char* kServerKey = "io.modelcontextprotocol/serverInfo";

ClientInfo clientFrom(const json& j) {
  ClientInfo c;
  if (!j.is_object()) return c;
  // "title" is the name meant for people.
  for (const char* k : {"title", "name"})
    if (c.name.empty() && j.contains(k) && j[k].is_string()) c.name = j[k].get<std::string>();
  if (j.contains("version") && j["version"].is_string()) c.version = j["version"].get<std::string>();
  return c;
}
}  // namespace

json errorResult(const std::string& text) {
  return {{"content", json::array({{{"type", "text"}, {"text", text}}})}, {"isError", true}};
}

void McpServer::offer(std::vector<ToolInfo> more, const std::string& about) {
  more_ = std::move(more);
  about_ = about;
}

std::string McpServer::told() const { return instructions() + about_; }

bool McpServer::knows(const std::string& tool) const {
  return findTool(tool) || std::any_of(more_.begin(), more_.end(), [&](auto& t) { return t.name == tool; });
}

json McpServer::toolsJson() const {
  json out = json::array();
  const bool slots = std::any_of(more_.begin(), more_.end(), [](auto& t) { return t.name == "open_slot"; });
  auto add = [&](const ToolInfo& t, bool takesSlot) {
    json schema = t.schema;
    if (findTool(t.name)) schema["properties"]["file"] = {{"type", "string"}, {"description", "An open file, by name, when several are open"}};
    if (takesSlot) schema["properties"]["slot"] = {{"type", "integer"}, {"description", "A headless slot; leave out for the open window"}};
    json a{{"title", t.title},
           {"readOnlyHint", t.effect == Effect::Look},
           {"destructiveHint", t.effect != Effect::Look},
           {"openWorldHint", false}};
    out.push_back({{"name", t.name}, {"title", t.title}, {"description", t.description}, {"inputSchema", schema}, {"annotations", a}});
  };
  for (auto& t : toolList()) add(t, slots);
  for (auto& t : more_) add(t, false);
  return out;
}

void McpServer::answer(const json& id, json result, bool cacheable) {
  result["resultType"] = "complete";
  result["_meta"][kServerKey] = {{"name", AK_APP_SLUG}, {"title", AK_APP_NAME}, {"version", version_}};
  if (cacheable) result["ttlMs"] = 300000, result["cacheScope"] = "public";
  hooks_.reply({{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(result)}});
}

void McpServer::result(const json& id, json r) { answer(id, std::move(r)); }

void McpServer::error(const json& id, int code, const std::string& message, json data) {
  json e{{"code", code}, {"message", message}};
  if (!data.is_null()) e["data"] = std::move(data);
  hooks_.reply({{"jsonrpc", "2.0"}, {"id", id}, {"error", std::move(e)}});
}

void McpServer::line(const std::string& text) {
  json m = json::parse(text, nullptr, false);
  if (m.is_discarded()) return error(nullptr, -32700, "This line is not JSON");
  if (m.is_array()) {  // batches existed in 2025-03-26
    for (auto& x : m) line(x.dump());
    return;
  }
  if (!m.is_object() || !m.contains("method") || !m["method"].is_string()) {
    if (m.is_object() && (m.contains("result") || m.contains("error"))) return;  // an answer to nothing we asked
    return error(m.is_object() && m.contains("id") ? m["id"] : json(nullptr), -32600, "Not a JSON-RPC request");
  }
  const std::string method = m["method"].get<std::string>();
  const json params = m.contains("params") && m["params"].is_object() ? m["params"] : json::object();
  if (!m.contains("id")) {
    if (method == "notifications/cancelled" && params.contains("requestId")) hooks_.cancel(params["requestId"]);
    return;
  }
  const json id = m["id"];
  if (!id.is_string() && !id.is_number_integer()) return error(nullptr, -32600, "A request id is text or a whole number");
  const json meta = params.contains("_meta") && params["_meta"].is_object() ? params["_meta"] : json::object();
  bool modern = false;
  ClientInfo client = legacyClient_;
  if (meta.contains(kVersionKey)) {
    modern = true;
    if (meta[kVersionKey] != kModern)
      return error(id, -32022, "Unsupported protocol version",
                   {{"supported", json::array({kModern})}, {"requested", meta[kVersionKey]}});
    if (meta.contains(kClientKey)) client = clientFrom(meta[kClientKey]);
  }

  if (method == "server/discover")
    return answer(id, {{"supportedVersions", json::array({kModern})}, {"capabilities", {{"tools", json::object()}, {"prompts", json::object()}}},
                       {"instructions", told()}}, true);
  if (method == "initialize") {
    legacyClient_ = clientFrom(params.value("clientInfo", json::object()));
    std::string want = params.contains("protocolVersion") && params["protocolVersion"].is_string()
                           ? params["protocolVersion"].get<std::string>() : std::string();
    if (std::find(kLegacy.begin(), kLegacy.end(), want) == kLegacy.end()) want = kLegacy.front();
    return answer(id, {{"protocolVersion", want},
                       {"capabilities", {{"tools", json::object()}, {"prompts", json::object()}}},
                       {"serverInfo", {{"name", AK_APP_SLUG}, {"title", AK_APP_NAME}, {"version", version_}}},
                       {"instructions", told()}});
  }
  if (method == "ping" && !modern) return answer(id, json::object());
  if (method == "tools/list") return answer(id, {{"tools", toolsJson()}}, true);
  if (method == "prompts/list") {
    json list = json::array();
    for (const Prompt& p : prompts()) list.push_back({{"name", p.name}, {"title", p.title}, {"description", p.description}});
    return answer(id, {{"prompts", list}}, true);
  }
  if (method == "prompts/get") {
    const std::string name = params.contains("name") && params["name"].is_string() ? params["name"].get<std::string>() : std::string();
    for (const Prompt& p : prompts())
      if (p.name == name)
        return answer(id, {{"description", p.description},
                           {"messages", json::array({{{"role", "user"}, {"content", {{"type", "text"}, {"text", p.text}}}}})}});
    return error(id, -32602, "Unknown prompt: " + name.substr(0, 80));
  }
  if (method == "tools/call") {
    if (!params.contains("name") || !params["name"].is_string()) return error(id, -32602, "The tool's name is missing");
    std::string name = params["name"].get<std::string>();
    if (!knows(name)) return error(id, -32602, "Unknown tool: " + name.substr(0, 80));
    json args = params.contains("arguments") && !params["arguments"].is_null() ? params["arguments"] : json::object();
    if (!args.is_object()) return error(id, -32602, "Tool arguments must be an object");
    return hooks_.call(id, name, args, client);
  }
  error(id, -32601, "Method not found: " + method.substr(0, 80));
}

}  // namespace ak::ai
