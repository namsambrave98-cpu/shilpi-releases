// design-studio-cli batch: one script over many files, each in a program of its own, so that one bad
// file cannot take the others with it. This part knows nothing about geometry.
#pragma once

#include <akriti/ai/tool_list.hpp>

#include <functional>
#include <iosfwd>
#include <string>
#include <vector>

namespace ak::ai {

struct BatchOptions {
  std::string script;
  std::vector<std::string> files;   // names, or names with * and ? in the last part
  std::string out;                  // folder for the results
  std::vector<std::string> to;      // endings to write: step, dwg, png ...
  std::string view;                 // for pictures
  std::vector<std::string> words;   // `args` in the script
  int jobs = 4;                     // files at once
  bool keepGoing = false;           // after one fails
  bool overwrite = false;           // results may replace files that are there
  bool dryRun = false;              // only say what would be done
  bool json = false;                // one line of JSON at the end
};

struct BatchJob {
  std::string in;
  std::vector<std::string> out;
};

struct BatchResult {
  bool ran = false, ok = false;
  json data;            // what the script gave
  std::string error;
};

std::vector<std::string> expandFiles(const std::vector<std::string>& names);
// Throws when something is wrong before anything has been run: no files, an output that is
// there already, two inputs with one output.
std::vector<BatchJob> planBatch(const BatchOptions& o);
// Runs `one` for each job, `atOnce` at a time. `told` hears each result as it comes, one at a
// time. Without keepGoing no new job starts after one has failed.
std::vector<BatchResult> runBatch(const std::vector<BatchJob>& jobs, int atOnce, bool keepGoing,
                                  const std::function<BatchResult(const BatchJob&)>& one,
                                  const std::function<void(const BatchJob&, const BatchResult&)>& told);
// What one run of the script printed, taken apart.
BatchResult readRun(const std::vector<std::string>& lines, int exitCode);
// The whole command. `program` and `before` start this design-studio-cli again. Gives the exit code.
int batch(const BatchOptions& o, const std::string& program, const std::vector<std::string>& before, std::ostream& out, std::ostream& err);

}  // namespace ak::ai
