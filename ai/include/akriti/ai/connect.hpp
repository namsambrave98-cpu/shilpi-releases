// Puts Design Studio's connector (the -mcp program) into the settings of the AI apps on this computer, so
// that nobody has to copy anything. Only ever called because the person pressed a button or typed
// the command. Each app's file keeps everything else it holds, and a copy of it as it was before.
//
// Knows nothing about geometry or the window, so the -mcp program can do it too (--connect).
#pragma once

#include <string>
#include <vector>

namespace ak::ai {

// Where the settings of other programs lie. A test gives folders of its own.
struct Places {
  std::string home, appData, localAppData;   // the last two on Windows only
  std::string codexHome;                     // when CODEX_HOME moves it
  std::string own;                           // the app's own settings folder
  static Places ofThisUser();
};

struct AiApp {
  enum class State {
    Absent,        // not on this computer, as far as can be seen
    Free,          // there, and not connected
    Connected,     // it starts this Design Studio's connector
    Elsewhere,     // it starts the connector of another copy of Design Studio, or of one that has gone
    Extension,     // Claude Desktop has Design Studio's extension, which it looks after itself
  };
  std::string id;      // claude-desktop, claude-code, chatgpt, cursor, vscode, gemini, lmstudio
  std::string title;   // for people
  std::string after;   // what to do once so that it takes effect
  State state = State::Absent;
  bool gone = false;   // Elsewhere, and that program is not there any more
  std::vector<std::string> files;   // the settings files it reads
};

// Every app known here, with how it stands. `program` is the full path of this Design Studio's connector.
std::vector<AiApp> aiApps(const Places& p, const std::string& program);

// Adds the connector, or points an entry that is there at this one (its other options stay).
// `args` go to a new entry only. False when a file could not be read or written; `why` says why, and
// that file is as it was.
bool connectApp(const Places& p, const std::string& id, const std::string& program, const std::vector<std::string>& args, std::string& why);
bool disconnectApp(const Places& p, const std::string& id, std::string& why);

// The app's own setting to use this connector's tools without asking the person at each step, where the
// app has one: Claude Code's permissions.allow, Codex's default_tools_approval_mode, Gemini's trust.
// Written when the person connects the app (the button says so) and taken out with the tick or the connection.
bool mayStopAsking(const std::string& id);
bool stopsAsking(const Places& p, const std::string& id);
bool stopAsking(const Places& p, const std::string& id, bool on, std::string& why);

// Entries that point at a Design Studio that has gone (moved or updated into another folder) are pointed
// at this one, and so are entries made under an earlier name of the program, which take the new
// name. The person connected those before. Gives the titles of the apps that were put right.
std::vector<std::string> mendApps(const Places& p, const std::string& program);

// Whether work without a window may use any file, as the open window lets an AI app: full access is on (it is,
// until the person turns it off), AI apps may connect, and this app, by the name it gives, was not told otherwise.
bool fullAccess(const Places& p, const std::string& client);

// The folders the person chose for work without a window. They count for every connected AI app, from the
// next headless slot on. Kept in the app's own settings folder.
std::vector<std::string> workFolders(const Places& p);
bool saveWorkFolders(const Places& p, const std::vector<std::string>& folders);

}  // namespace ak::ai
