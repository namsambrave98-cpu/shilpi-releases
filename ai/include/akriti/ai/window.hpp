// Finds the Akriti window that is open on this computer, for the programs that work in it.
#pragma once

#include <akriti/ai/pipe.hpp>

#include <memory>

namespace ak::ai {

// With several windows open, the one the person used last. Null when none answers.
std::unique_ptr<pipe::Client> findWindow();

inline constexpr const char* kNoWindow =
    AK_APP_NAME " is not open on this computer, or its AI connection is switched off. Ask the person to open " AK_APP_NAME " (and "
    "check the AI tab if it is open), then try again.";

}  // namespace ak::ai
