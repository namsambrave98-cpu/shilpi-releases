// The part of akriti-cli that works on whole files (3D model, 2D drawing, nodes, pages) and runs scripts.
#pragma once

#include <akriti/ai/headless.hpp>

#include <string>
#include <vector>

namespace ak::cli {

// A headless Akriti that talks on the terminal and draws its pictures.
void setUp(ai::Headless& h);

struct ScriptJob {
  std::string code, file;            // `file` for the messages only
  std::vector<std::string> in, out, args;
  std::string view;                  // for picture files among `out`
  bool live = false;                 // in the open window
  bool json = false;                 // the whole outcome as one line of JSON
};
int script(const ScriptJob& job);

// Writes any format, pictures included.
void write(ai::Headless& h, const std::string& path, const std::string& view);
std::string readAll(const std::string& path);   // "-" is standard input
int see(const std::string& in, const std::string& view, const std::string& out, bool live);
int model(const std::string& in, bool live);
int guide(const std::string& words);
// The `steel ...` verbs; `a` starts at "steel".
int steel(const std::vector<std::string>& a, const std::vector<std::string>& out, bool json, bool inPlace);

}  // namespace ak::cli
