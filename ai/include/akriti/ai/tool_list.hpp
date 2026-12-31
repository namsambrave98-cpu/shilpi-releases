// The tools an AI can use in Akriti. One list serves the MCP server and the AI panel.
#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <vector>

namespace ak::ai {

using json = nlohmann::ordered_json;

enum class Effect {
  Look,    // reads only
  Change,  // changes the model on screen, always as one undo step
  Files,   // reads or writes a file: asks the person in the app every time
};

struct ToolInfo {
  std::string name, title, description;
  json schema;  // JSON Schema of the arguments
  Effect effect = Effect::Look;
};

const std::vector<ToolInfo>& toolList();
const ToolInfo* findTool(const std::string& name);

// Ready commands an AI app offers the person (MCP "prompts"). They cost nothing until chosen.
struct Prompt {
  std::string name, title, description, text;
};
const std::vector<Prompt>& prompts();

// What an AI is told about Akriti as a whole.
const std::string& instructions();

// The channel the app listens on (pipe.hpp).
inline constexpr const char* kChannel = "akriti-ai";

}  // namespace ak::ai
