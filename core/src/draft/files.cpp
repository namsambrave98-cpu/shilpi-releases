#include <akriti/draft/files.hpp>

#include <akriti/draft/file.hpp>
#include <akriti/draft/text.hpp>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <system_error>

#if defined(_WIN32)
#define NOMINMAX
#include <windows.h>
#else
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace ak::draft {

namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) {
  auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
std::string ending(const std::string& p) {
  std::string e = str(u8(p).extension());
  for (auto& c : e) c = char(std::tolower((unsigned char)c));
  return e;
}
std::optional<std::string> slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  std::ostringstream o;
  o << f.rdbuf();
  return o.str();
}
bool copyOver(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
  if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) return false;
  SetFileAttributesW(to.c_str(), FILE_ATTRIBUTE_NORMAL);
  return true;
#else
  std::error_code ec;
  fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
  return !ec;
#endif
}
bool spill(const fs::path& p, const std::string& s) {
  fs::path t = p;
  t += ".part";
  {
    std::ofstream f(t, std::ios::binary);
    f.write(s.data(), std::streamsize(s.size()));
    if (!f.flush()) return false;
  }
  std::error_code ec;
  fs::rename(t, p, ec);
  if (!ec) return true;
  const bool ok = copyOver(t, p);
  fs::remove(t, ec);
  return ok;
}
fs::path remarksOf(fs::path p) { p += ".txt"; return p; }

fs::path converter() {
#if defined(_WIN32)
  wchar_t b[4096];
  const DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  return fs::path(std::wstring(b, n)).parent_path() / AK_APP_SLUG "-dwg.exe";
#else
  if (const char* e = std::getenv("AKRITI_DWG")) return e;
  std::error_code ec;
#if defined(__APPLE__)
  char b[4096];
  uint32_t n = sizeof b;
  const fs::path p = _NSGetExecutablePath(b, &n) == 0 ? fs::weakly_canonical(b, ec) : fs::path();
  if (p.empty()) ec = std::make_error_code(std::errc::no_such_file_or_directory);
#else
  auto p = fs::read_symlink("/proc/self/exe", ec);
#endif
  return (ec ? fs::current_path() : p.parent_path()) / AK_APP_SLUG "-dwg";
#endif
}

// A folder of its own for each program that runs, removed when the program ends.
struct Work {
  fs::path folder;
  int n = 0;
  Work() {
#if defined(_WIN32)
    const auto pid = GetCurrentProcessId();
#else
    const auto pid = getpid();
#endif
    std::error_code ec;
    folder = fs::temp_directory_path(ec) / ("akriti-files-" + std::to_string(pid) + "-" + std::to_string(reinterpret_cast<std::uintptr_t>(this) & 0xFFFFFF));
    fs::create_directories(folder, ec);
#if !defined(_WIN32)
    fs::permissions(folder, fs::perms::owner_all, ec);
#endif
  }
  ~Work() {
    std::error_code ec;
    fs::remove_all(folder, ec);
  }
  fs::path file(const std::string& end) { return folder / ("a" + std::to_string(++n) + end); }
};
Work& work() {
  static Work w;
  return w;
}

int convert(const std::vector<fs::path>& args) {
  const fs::path exe = converter();
  std::error_code ec;
  if (!fs::exists(exe, ec)) return -1;
#if defined(_WIN32)
  std::wstring line = L"\"" + exe.wstring() + L"\"";
  for (auto& a : args) line += L" \"" + a.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(exe.c_str(), line.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) return -1;
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return int(code);
#else
  std::vector<std::string> s{exe.string()};
  for (auto& a : args) s.push_back(a.string());
  std::vector<char*> v;
  for (auto& a : s) v.push_back(a.data());
  v.push_back(nullptr);
  pid_t pid;
  if (posix_spawn(&pid, s[0].c_str(), nullptr, nullptr, v.data(), environ)) return -1;
  int st = 0;
  waitpid(pid, &st, 0);
  return WIFEXITED(st) ? WEXITSTATUS(st) : 1;
#endif
}
const char* kNoConverter = "The DWG part of " AK_APP_NAME " (" AK_APP_SLUG "-dwg) is missing next to the program.";
void trim(std::string& s) {
  while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
}

}  // namespace

bool isDrawingFile(const std::string& path) {
  const std::string e = ending(path);
  return e == ".dwg" || e == ".dxf" || e == ".akd";
}
bool dwgReady() {
  std::error_code ec;
  return fs::exists(converter(), ec);
}

void blankDrawing(MemDb& db) {
  Tables t;
  t.linetypes = standardLinetypes(true);
  t.textStyles[0].font = "simplex.shx";
  t.luprec = 2;
  t.metric = true;
  LayoutDef a, b;
  b.name = "Layout2";
  t.layouts = {a, b};
  db.setTables(t);
}

bool readDrawingFile(const std::string& path, MemDb& db, std::string& notes, std::string* original) {
  notes.clear();
  addFontFolder(str(u8(path).parent_path()));
  const std::string e = ending(path);
  std::optional<std::string> text;
  std::error_code ec;
  if (e == ".akd") {
    text = slurp(u8(path));
    if (!text) notes = "The file could not be read.";
  } else {
    const fs::path mine = work().file(e), out = work().file(".akd");
    if (!copyOver(u8(path), mine)) return notes = "The file could not be read.", false;
    const int r = convert({"read", mine, out});
    if (r == 0) text = slurp(out);
    if (auto n = slurp(remarksOf(out))) notes = *n;
    if (r < 0) notes = kNoConverter;
    fs::remove(out, ec);
    fs::remove(remarksOf(out), ec);
    if (original && text) *original = str(mine);
    else fs::remove(mine, ec);
  }
  trim(notes);
  if (!text) return false;
  std::string why;
  if (!readDrawing(*text, db, why)) return notes = why, false;
  if (!why.empty()) notes += (notes.empty() ? "" : "\n") + why;
  return true;
}

bool writeDrawingFile(const std::string& path, const MemDb& db, std::string& notes, const std::string& original) {
  notes.clear();
  const std::string e = ending(path);
  const std::string text = writeDrawing(db, e != ".akd", str(u8(path).parent_path()));
  if (e == ".akd") {
    if (spill(u8(path), text)) return true;
    return notes = "Could not write " + path, false;
  }
  std::error_code ec;
  const fs::path in = work().file(".akd"), out = work().file(e);
  if (!spill(in, text)) return notes = "Could not write a temporary file", false;
  std::vector<fs::path> args{"write", in, out};
  if (!original.empty()) args.push_back(u8(original));
  const int r = convert(args);
  if (auto n = slurp(remarksOf(out))) notes = *n;
  trim(notes);
  fs::remove(in, ec);
  fs::remove(remarksOf(out), ec);
  if (r != 0) return notes = r < 0 ? kNoConverter : "Could not save. " + notes, false;
  const bool ok = copyOver(out, u8(path));
  fs::remove(out, ec);
  if (!ok) notes = "Could not write " + path + ". Is it open in another program?";
  return ok;
}

}  // namespace ak::draft
