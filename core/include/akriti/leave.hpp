// Ending a program. On Windows a library's worker threads are gone before the library tidies up,
// and it can then wait for them for ever: the window closes and the program stays behind.
#pragma once

namespace ak {
[[noreturn]] void leave(int code);  // everything of ours has to be saved and closed by now
}
