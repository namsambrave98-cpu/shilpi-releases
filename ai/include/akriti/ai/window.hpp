// Finds the Akriti window that is open on this computer, for the programs that work in it.
#pragma once

#include <akriti/ai/pipe.hpp>

#include <memory>
#include <set>
#include <utility>
#include <vector>

namespace ak::ai {

// With several windows open, the one the person used last. Null when none answers.
std::unique_ptr<pipe::Client> findWindow();
// Every window that answers, by its slot, but for the slots in `have`.
std::vector<std::pair<int, std::unique_ptr<pipe::Client>>> findWindows(const std::set<int>& have = {});

inline constexpr const char* kNoWindow =
    AK_APP_NAME " is not open on this computer, or its AI connection is switched off. Ask the person to open " AK_APP_NAME " (and "
    "check the AI tab if it is open), then try again.";

}  // namespace ak::ai
