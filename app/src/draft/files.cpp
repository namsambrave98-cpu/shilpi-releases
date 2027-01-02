// Opening, saving and plotting.
#include "ui.hpp"

#include "../file_dialog.hpp"
#include <akriti/layouts.hpp>
#include <akriti/sheet_templates.hpp>

#include <akriti/draft/text.hpp>
#include <akriti/draft/display.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/note.hpp>
#include <akriti/draft/pdf.hpp>
#include <akriti/draft/spell.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#if defined(_WIN32)
#undef NOUSER   // OpenCASCADE's headers, included above, ask windows.h to leave SW_SHOWNORMAL out
#include <windows.h>
#include <shellapi.h>
#else
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

namespace ak::app {

using namespace ak::draft;
namespace fs = std::filesystem;

namespace {
fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }

fs::path programFolder() {
#if defined(_WIN32)
  wchar_t b[4096];
  DWORD n = GetModuleFileNameW(nullptr, b, 4096);
  return fs::path(std::wstring(b, n)).parent_path();
#elif defined(__APPLE__)
  char b[4096];
  uint32_t n = sizeof b;
  std::error_code ec;
  return _NSGetExecutablePath(b, &n) == 0 ? fs::weakly_canonical(b, ec).parent_path() : fs::current_path();
#else
  std::error_code ec;
  auto p = fs::read_symlink("/proc/self/exe", ec);
  return ec ? fs::current_path() : p.parent_path();
#endif
}
fs::path ownFolder() {
  fs::path p;
  if (const char* e = std::getenv("AKRITI_HOME")) p = u8(e);
#if defined(_WIN32)
  else if (const wchar_t* a = _wgetenv(L"LOCALAPPDATA")) p = fs::path(a) / "Akriti";
#else
  else if (const char* h = std::getenv("HOME")) p = u8(h) / ".local" / "share" / AK_APP_SLUG;
#endif
  else p = fs::temp_directory_path() / "akriti";
  std::error_code ec;
#if !defined(_WIN32)
  // The folder carried the program's name before the rename: bring it along once.
  if (p.filename() == AK_APP_SLUG && !fs::exists(p, ec) && fs::is_directory(p.parent_path() / "shilpi", ec)) fs::rename(p.parent_path() / "shilpi", p, ec);
#endif
  fs::create_directories(p, ec);
  return p;
}
std::optional<std::string> slurp(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return {};
  std::ostringstream o;
  o << f.rdbuf();
  return o.str();
}
// fs::copy_file cannot replace a file in MinGW builds, so Windows does it.
bool copyOver(const fs::path& from, const fs::path& to) {
#if defined(_WIN32)
  if (!CopyFileW(from.c_str(), to.c_str(), FALSE)) return false;
  SetFileAttributesW(to.c_str(), FILE_ATTRIBUTE_NORMAL);   // a copy of a read-only file is ours to change
  return true;
#else
  std::error_code ec;
  fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
  return !ec;
#endif
}
fs::path remarksOf(fs::path p) { p += ".txt"; return p; }
// Written beside the target and moved over it, so a failed save never leaves half a file.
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

// Runs the DWG converter that sits next to the program, without a console window.
int convert(const std::vector<fs::path>& args) {
#if defined(_WIN32)
  fs::path exe = programFolder() / AK_APP_SLUG "-dwg.exe";
  std::error_code ec;
  if (!fs::exists(exe, ec)) return -1;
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
  fs::path exe = programFolder() / AK_APP_SLUG "-dwg";
  if (const char* e = std::getenv("AKRITI_DWG")) exe = e;
  std::error_code ec;
  if (!fs::exists(exe, ec)) return -1;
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
std::string ending(const std::string& p) { return lower(str(u8(p).extension())); }
fs::path scratch(const char* end) {
  static int n = 0;
#if defined(_WIN32)
  auto pid = GetCurrentProcessId();
#else
  auto pid = getpid();
#endif
  fs::path d = ownFolder() / "work";
  std::error_code ec;
  fs::create_directories(d, ec);
  return d / ("a" + std::to_string(pid) + "-" + std::to_string(++n) + end);
}
struct Paper { const char* n; double w, h; };
const Paper kPapers[] = {{"A4", 297, 210}, {"A3", 420, 297}, {"A2", 594, 420}, {"A1", 841, 594}, {"A0", 1189, 841}, {"Letter", 279.4, 215.9}, {"Tabloid", 431.8, 279.4}, {"Arch D", 914.4, 609.6}};
}  // namespace

void openWithSystem(const std::string& p) {
#if defined(_WIN32)
  ShellExecuteW(nullptr, L"open", u8(p).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
  (void)p;
#endif
}

// Any drawing file into `db`. `copy`: keep the converter's private copy, and say where it is.
bool DraftUi::readFile(const std::string& path, MemDb& db, std::string& notes, std::string* copy) {
  if (auto page = pdfPage(path)) return readPdf(page->first, page->second, false, db, notes, "");
  addFontFolder(str(u8(path).parent_path()));
  const std::string e = ending(path);
  std::optional<std::string> text;
  std::error_code ec;
  if (e == ".akd") text = slurp(u8(path));
  else {
    // The converter works on a private copy, which saving later uses to keep what Akriti does not show.
    const fs::path mine = scratch(e.c_str()), out = scratch(".akd");
    if (!copyOver(u8(path), mine)) { notes = "The file could not be read."; return false; }
    const int r = convert({"read", mine, out});
    if (r == 0) text = slurp(out);
    if (auto n = slurp(remarksOf(out))) notes = *n;
    if (r < 0) notes = "The DWG part of " AK_APP_NAME " (" AK_APP_SLUG "-dwg) is missing next to the program.";
    fs::remove(out, ec);
    fs::remove(remarksOf(out), ec);
    if (copy && text) *copy = str(mine);
    else fs::remove(mine, ec);
  }
  while (!notes.empty() && (notes.back() == '\n' || notes.back() == '\r')) notes.pop_back();
  std::string why;
  if (!text) return false;
  if (!readDrawing(*text, db, why)) { notes = why; return false; }
  if (!why.empty()) notes += (notes.empty() ? "" : "\n") + why;
  return true;
}

// One page of a PDF, in inches: to draw over, or as objects. Its pictures go to `pictures`, or to Akriti's own folder.
bool DraftUi::readPdf(const std::string& file, int page, bool objects, MemDb& db, std::string& notes, const std::string& pictures) {
  std::error_code ec;
  const auto stamp = fs::last_write_time(u8(file), ec).time_since_epoch().count();
  const auto id = std::hash<std::string>{}(str(fs::absolute(u8(file), ec)) + std::to_string(static_cast<long long>(stamp)));
  std::ostringstream key;
  key << std::hex << id;
  const fs::path folder = pictures.empty() ? ownFolder() / "pdf" / key.str() : u8(pictures), mine = scratch(".pdf"), out = scratch(".akd");
  std::string tag = pictures.empty() ? "page" : str(u8(file).stem());
  tag += "-" + std::to_string(page);
  if (!copyOver(u8(file), mine)) { notes = "The file could not be read."; return false; }
  const int r = convert({"pdf", mine, out, u8(std::to_string(page)), objects ? "objects" : "trace", folder, u8(tag)});
  std::optional<std::string> text;
  if (r == 0) text = slurp(out);
  if (auto n = slurp(remarksOf(out))) notes = *n;
  if (r < 0) notes = "The part of " AK_APP_NAME " that reads files (" AK_APP_SLUG "-dwg) is missing next to the program.";
  for (auto& f : {out, remarksOf(out), mine}) fs::remove(f, ec);
  while (!notes.empty() && (notes.back() == '\n' || notes.back() == '\r')) notes.pop_back();
  std::string why;
  if (!text) return false;
  if (!readDrawing(*text, db, why)) { notes = why; return false; }
  if (objects) settlePdf(db);
  return true;
}
// The size of each page in inches.
std::vector<std::pair<double, double>> DraftUi::pdfPages(const std::string& file) {
  std::vector<std::pair<double, double>> all;
  const fs::path mine = scratch(".pdf"), out = scratch(".txt");
  std::error_code ec;
  if (!copyOver(u8(file), mine)) { print("Could not read " + str(u8(file).filename()) + "."); return all; }
  const int r = convert({"pages", mine, out});
  if (r == 0) if (auto t = slurp(out)) { std::istringstream s(*t); for (double w, h; s >> w >> h;) all.push_back({w, h}); }
  if (all.empty()) {
    auto n = slurp(remarksOf(out));
    print("Could not read " + str(u8(file).filename()) + ". " + (r < 0 ? "The part of " AK_APP_NAME " that reads files (" AK_APP_SLUG "-dwg) is missing next to the program." : n ? *n : ""));
  }
  for (auto& f : {out, remarksOf(out), mine}) fs::remove(f, ec);
  return all;
}
// A page as an attached drawing, then its place is asked for.
void DraftUi::attachPdf(const std::string& file, int page) {
  std::string name = str(u8(file).stem());
  std::replace(name.begin(), name.end(), '|', '_');
  if (page > 1) name += " - page " + std::to_string(page);
  const std::string path = pdfPath(written(file), page);
  if (auto* had = d().db.tables().block(name); had && !sameName(had->path, path)) for (int n = 1;; ++n) if (std::string q = name + "-" + std::to_string(n); !d().db.tables().block(q)) { name = q; break; }
  if (auto* had = d().db.tables().block(name); !had || had->entities.empty()) {
    changeTables("Attach PDF", [&](Tables& t) {
      draft::BlockDef b;
      b.name = name;
      b.path = path;
      t.blocks[name] = std::make_shared<const draft::BlockDef>(b);
    });
    if (!loadXref(d(), name)) { changeTables("Attach PDF", [&](Tables& t) { t.blocks.erase(name); }); return; }
  }
  ses().str["pdfname"] = name;
  run("PDFATTACH");
}
// A page as objects, those kinds that were asked for.
std::shared_ptr<Clipboard> DraftUi::pdfObjects(const std::string& file, int page, const PdfWants& w) {
  MemDb q;
  std::string notes;
  const std::string beside = d().folder.empty() ? "" : str(u8(d().folder) / "PDF pictures");
  if (!readPdf(file, page, true, q, notes, beside)) { print("Could not read " + str(u8(file).filename()) + ". " + notes); return nullptr; }
  if (!notes.empty()) print(notes);
  auto c = std::make_shared<Clipboard>();
  c->tables = q.tables();
  for (Id i : q.orderOf("")) {
    Entity e = *q.get(i);
    if ((e.type == EType::Text && !w.texts) || (e.type == EType::Hatch && !w.fills) || (e.type == EType::Image && !w.pictures) || (e.isCurve() && !w.lines)) continue;
    if (e.type == EType::Image) e.text = written(e.text);
    if (w.oneLayer) e.props.layer = d().db.tables().current.layer;
    c->entities.push_back(std::move(e));
  }
  if (c->entities.empty()) print("There is nothing of that kind on the page.");
  return c;
}

bool DraftUi::open(const std::string& path) {
  for (std::size_t i = 0; i < docs_.size(); ++i) if (!docs_[i]->path.empty() && sameName(docs_[i]->path, path)) { cur_ = int(i); return true; }
  auto k = std::make_unique<Drawing>([this](const std::string& s) { print(s); });
  std::string notes;
  if (!readFile(path, k->db, notes, &k->source)) { print("Could not open " + str(u8(path).filename()) + ". " + notes); return false; }
  k->name = str(u8(path).filename());
  k->path = path;
  k->folder = str(u8(path).parent_path());
  k->session.str["folder"] = k->folder;
  loadXrefs(*k);
  k->saved = k->db.change();
  // An untouched first drawing gives way to the one opened.
  if (docs_.size() == 1 && docs_[0]->path.empty() && !dirty(*docs_[0])) docs_.clear();
  docs_.push_back(std::move(k));
  cur_ = int(docs_.size()) - 1;
  hot_.clear();
  auto many = [](std::size_t n, const char* what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); };
  print("Opened " + d().name + ": " + many(d().db.size(), "object") + ", " + many(d().db.tables().layers.size(), "layer") + ".");
  if (!notes.empty()) print(notes);
  return true;
}

// ---- attached drawings and pictures -------------------------------------------------------------------------------------

// Read the contents of attached drawings, and of those attached to them.
bool DraftUi::fillXrefs(MemDb& db, const std::string& folder, std::vector<std::string> above, std::vector<std::string>& missing, const std::string& only) {
  bool any = false;
  std::vector<std::shared_ptr<const draft::BlockDef>> all;
  for (auto& [n, b] : db.tables().blocks) if (!b->path.empty() && !fromXref(b->name) && (only.empty() || sameName(only, b->name))) all.push_back(b);
  for (auto& b : all) {
    if (b->unloaded && only.empty()) continue;
    if (above.size() > 1 && b->overlay) continue;            // an overlay is only seen in the drawing it was attached to
    const std::string f = findFile(b->path, folder);
    if (f.empty()) { missing.push_back(b->name + " (" + b->path + ")"); continue; }
    if (above.size() > 12 || std::any_of(above.begin(), above.end(), [&](auto& q) { return sameName(q, f); })) continue;
    MemDb q;
    std::string notes;
    if (!readFile(f, q, notes)) { missing.push_back(b->name + " (" + notes + ")"); continue; }
    auto down = above;
    down.push_back(f);
    fillXrefs(q, str(u8(f).parent_path()), down, missing);
    std::vector<Entity> es;
    for (Id i : q.orderOf("")) es.push_back(*q.get(i));
    Tables t = db.tables();
    attachDrawing(t, b->name, q.tables(), es);
    db.setTables(std::move(t));
    any = true;
  }
  return any;
}
void DraftUi::loadXrefs(Drawing& k) {
  std::vector<std::string> missing;
  fillXrefs(k.db, k.folder, {k.path}, missing);
  for (auto& m : missing) print("Attached drawing not found: " + m);
}
bool DraftUi::loadXref(Drawing& k, const std::string& block) {
  std::vector<std::string> missing;
  const bool clean = !k.dirty();
  const bool ok = fillXrefs(k.db, k.folder, {k.path}, missing, block == "*" ? "" : block);
  for (auto& m : missing) print("Attached drawing not found: " + m);
  if (clean) k.saved = k.db.change();
  return ok;
}
std::string DraftUi::written(const std::string& path) const {
  if (d().folder.empty()) return path;
  const fs::path rel = u8(path).lexically_normal().lexically_relative(u8(d().folder).lexically_normal());
  if (rel.empty() || std::count(rel.begin(), rel.end(), fs::path("..")) > 3) return path;
  return str(rel);
}
void DraftUi::attachXref(bool overlay) {
  std::string p = openFileDialog("Attach a drawing", {{"Drawings", {"dwg", "dxf", "akd", "pdf"}}});
  if (p.empty()) return;
  if (pdfPage(p)) { choosePdf(p, false); return; }
  if (sameName(p, d().path)) { print("A drawing cannot be attached to itself."); return; }
  std::string name = str(u8(p).stem());
  std::replace(name.begin(), name.end(), '|', '_');
  const std::string path = written(p);
  if (auto* had = d().db.tables().block(name); had && !(sameName(had->path, path))) for (int n = 1;; ++n) if (std::string q = name + "-" + std::to_string(n); !d().db.tables().block(q)) { name = q; break; }
  changeTables("Attach drawing", [&](Tables& t) {
    draft::BlockDef b;
    b.name = name;
    b.path = path;
    b.overlay = overlay;
    t.blocks[name] = std::make_shared<const draft::BlockDef>(b);
  });
  if (!loadXref(d(), name)) { changeTables("Attach drawing", [&](Tables& t) { t.blocks.erase(name); }); return; }
  print("Attached \"" + name + "\".");
  ses().str["insname"] = name;
  run("INSERT;");
}
void DraftUi::attachPicture() {
  std::string p = openFileDialog("Put a picture in the drawing", {{"Pictures", {"png", "jpg", "jpeg", "bmp", "tga", "gif"}}});
  if (p.empty()) return;
  auto z = bitmapSize(p);
  if (!z) { print("Cannot read " + str(u8(p).filename()) + "."); return; }
  ses().str["imgfile"] = written(p);
  ses().num["imgw"] = z->first;
  ses().num["imgh"] = z->second;
  run("-IMAGE");
}
// The drawing moves to another folder: what it points to beside itself must still be found.
void DraftUi::setFolder(Drawing& k, const std::string& path) {
  const std::string now = str(u8(path).parent_path());
  if (now == k.folder) return;
  auto moved = [&](std::string& f) {
    if (u8(f).is_absolute() || k.folder.empty()) return false;
    const std::string at = findFile(f, k.folder);
    if (at.empty()) return false;
    const fs::path rel = u8(at).lexically_normal().lexically_relative(u8(now).lexically_normal());
    const std::string to = rel.empty() ? at : str(rel);
    if (to == f) return false;
    f = to;
    return true;
  };
  Tables t = k.db.tables();
  bool any = false;
  for (auto& [n, b] : t.blocks) if (!b->path.empty()) { draft::BlockDef q = *b; if (moved(q.path)) b = std::make_shared<const draft::BlockDef>(q), any = true; }
  std::vector<std::string> spaces{""};
  for (auto& l : t.layouts) spaces.push_back(l.name);
  for (auto& sp : spaces) for (Id i : std::vector<Id>(k.db.orderOf(sp))) if (k.db.get(i)->type == EType::Image) { Entity e = *k.db.get(i); if (moved(e.text)) k.db.set(i, e); }
  if (any) k.db.setTables(std::move(t));
  k.folder = now;
  k.session.str["folder"] = now;
}

void DraftUi::openDialog() {
  std::string p = openFileDialog("Open a drawing", {{"Drawings", {"dwg", "dxf", "akd", "3dm", "ish", "akr"}}, {"All files", {"*"}}});
  if (p.empty()) return;
  if (handles(p)) open(p);
  else host_.openOther(p);
}

bool DraftUi::saveTo(const std::string& path) {
  if (ses().busy()) ses().escape();
  setFolder(d(), path);
  d().db.file = path;
  d().db.updateFields(true);
  const std::string e = ending(path), text = writeDrawing(d().db, ending(path) != ".akd", d().folder);
  std::error_code ec;
  if (e == ".akd") {
    if (!spill(u8(path), text)) { print("Could not write " + path + "."); return false; }
  } else {
    fs::path in = scratch(".akd"), out = scratch(e.c_str());
    if (!spill(in, text)) { print("Could not write a temporary file."); return false; }
    std::vector<fs::path> args{"write", in, out};
    if (!d().source.empty()) args.push_back(u8(d().source));
    int r = convert(args);
    std::string notes;
    if (auto n = slurp(remarksOf(out))) notes = *n;
    fs::remove(in, ec);
    fs::remove(remarksOf(out), ec);
    if (r != 0) { print(r < 0 ? "The DWG part of " AK_APP_NAME " (" AK_APP_SLUG "-dwg) is missing next to the program." : "Could not save. " + notes); return false; }
    // The version before stays beside it, as other drafting programs do.
    if (fs::exists(u8(path), ec)) { fs::path bak = u8(path); bak.replace_extension(".bak"); copyOver(u8(path), bak); }
    if (!copyOver(out, u8(path))) { print("Could not write " + path + ". Is it open in another program?"); std::error_code e2; fs::remove(out, e2); return false; }
    // From now on the saved file is what later saves build on, with its new object numbers.
    if (auto back = [&]() -> std::optional<std::string> {
          fs::path again = scratch(".akd");
          if (convert({"read", out, again}) != 0) return {};
          auto t = slurp(again);
          std::error_code e2;
          fs::remove(again, e2);
          fs::remove(remarksOf(again), e2);
          return t;
        }()) {
      // Only the handles are taken over, in order, when the count agrees.
      MemDb q;
      std::string why;
      if (readDrawing(*back, q, why)) {
        bool same = true;
        std::vector<std::string> spaces{""};
        for (auto& l : d().db.tables().layouts) spaces.push_back(l.name);
        for (auto& sp : spaces) same &= q.orderOf(sp).size() == d().db.orderOf(sp).size();
        if (same) {
          for (auto& sp : spaces) {
            auto &a = d().db.orderOf(sp), &b = q.orderOf(sp);
            for (std::size_t i = 0; i < a.size(); ++i) d().db.setHandle(a[i], q.get(b[i])->handle);
          }
          if (!d().source.empty()) fs::remove(u8(d().source), ec);
          d().source = str(out);
        } else fs::remove(out, ec);
      }
    }
    if (!notes.empty()) { while (!notes.empty() && notes.back() == '\n') notes.pop_back(); print(notes); }
  }
  d().path = path;
  d().name = str(u8(path).filename());
  d().saved = d().db.change();
  print("Saved " + d().name + ".");
  return true;
}

// WBLOCK: the gathered objects become a drawing file, their base point at 0,0.
void DraftUi::writeBlock() {
  auto& b = ses().outbox;
  std::string p = saveFileDialog("Write to a new drawing", {{"AutoCAD and GstarCAD 2018 drawing", {"dwg"}}, {"DXF", {"dxf"}}, {AK_APP_NAME " drawing text", {"akd"}}}, "new block.dwg");
  if (p.empty()) return;
  if (!handles(p)) p += ".dwg";
  MemDb q;
  Tables t = b.tables;
  t.layouts = {LayoutDef{}};
  q.setTables(t);
  for (auto e : b.entities) {
    transform(e, Xform::move(-b.base));
    e.handle.clear();
    e.group.clear();
    e.space.clear();
    if (e.type != EType::Viewport) q.add(e);
  }
  const std::string e = ending(p), text = writeDrawing(q, e != ".akd", d().folder);
  bool good = false;
  if (e == ".akd") good = spill(u8(p), text);
  else {
    std::error_code ec;
    fs::path in = scratch(".akd"), out = scratch(e.c_str());
    if (spill(in, text) && convert({"write", in, out}) == 0) good = copyOver(out, u8(p));
    std::error_code e2;
    fs::remove(in, e2);
    fs::remove(out, e2);
    fs::remove(remarksOf(out), e2);
  }
  print(good ? std::to_string(q.size()) + " object(s) written to " + str(u8(p).filename()) + "." : "Could not write " + p + ".");
}

// A script file: typed input, one answer after another. A blank line is Enter, ';' starts a remark.
void DraftUi::runScript() {
  std::string p = openFileDialog("Run a script", {{"Scripts", {"scr", "txt"}}, {"All files", {"*"}}});
  if (!p.empty()) playScript(p);
}
void DraftUi::playScript(const std::string& p) {
  auto t = slurp(u8(p));
  if (!t) { print("Could not read " + p + "."); return; }
  std::istringstream f(*t);
  for (std::string l; std::getline(f, l);) {
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (!l.empty() && l[0] == ';') continue;
    if (l.empty()) { if (ses().busy()) ses().enter(); }
    else if (!ses().busy() && (l[0] == '(' || l[0] == '!')) ses().text(l);
    else ses().script(l);
    requests();
  }
  print("Script finished.");
}

// ---- plot -------------------------------------------------------------------------------------------------------------

PlotJob plotJob(const MemDb& db, const std::string& space) {
  PlotJob j;
  j.space = space;
  for (auto& l : db.tables().layouts) if (l.name == space) j.width = l.width, j.height = l.height, j.margin = l.margin, j.colours = l.plotStyle, j.unit = l.unit, j.ox = l.ox, j.oy = l.oy;
  return j;
}

std::vector<PlotJob> DraftUi::plotJobs() const {
  auto& p = plotSet_;
  const std::string& sp = d().shown();
  std::vector<PlotJob> pages;
  if (!sp.empty()) {
    if (p.what == 3) for (auto& l : d().db.tables().layouts) { if (!d().db.orderOf(l.name).empty()) pages.push_back(plotJob(d().db, l.name)); }
    else pages.push_back(plotJob(d().db, sp));
    for (auto& j : pages) j.lineweights = p.weights;
  } else {
    PlotJob j;
    for (auto& q : kPapers) if (p.paper == q.n) j.width = p.landscape ? q.w : q.h, j.height = p.landscape ? q.h : q.w;
    if (p.paper == "Custom") j.width = p.customW, j.height = p.customH;
    if (p.what == 0) { P2 h{double(areaSize_.x) / 2, double(areaSize_.y) / 2}; h = h * d().view().pixel; j.window = {d().view().center - h, d().view().center + h}; }
    if (p.what == 2) j.window = p.window;
    j.scale = p.fit ? 0 : 1 / std::max(1e-9, p.scale);
    j.centre = p.centre;
    j.offX = p.offX;
    j.offY = p.offY;
    j.lineweights = p.weights;
    j.colours = p.style == 1 ? "Monochrome" : p.style == 2 ? "Grey" : "Colour";
    pages.push_back(j);
  }
  const auto& dest = ak::app::printDestination();
  for (auto& j : pages) j.folder = d().folder, j.plotStyles = dest.plotStyles, j.cutMarks = dest.cutMarks, j.bleed = dest.bleed;
  return pages;
}

bool DraftUi::plotPdf(const std::string& path) {
  auto pages = plotJobs();
  if (pages.empty()) { print("Nothing to plot."); return false; }
  d().db.updateFields(true);
  std::string pdf;
  try {
    pdf = draft::plotPdf(d().db, pages);
  } catch (const std::exception& e) {
    print(e.what());
    return false;
  }
  if (!spill(u8(path), pdf)) { print("Could not write " + path + "."); return false; }
  std::string said = "Plotted to " + str(u8(path).filename()) + ", " + std::to_string(pages.size()) + (pages.size() == 1 ? " page." : " pages.");
  if (!d().shown().empty() && plotSet_.what == 3)
    if (const auto n = d().db.tables().layouts.size() - pages.size(); n > 0 && n < 100000) said += " " + std::to_string(n) + (n == 1 ? " empty sheet was" : " empty sheets were") + " left out.";
  print(said);
  return true;
}

void DraftUi::plotWindow() {
  {
    std::string t;
    double w = 0, h = 0;
    if (templates_.draw(t, w, h)) {
      try {
        const auto templ = sheets::templates::find(t);
        const std::string sheet = sheets::templates::newSheet(d().db, templ, w, h, templates_.name, templates_.margin, templates_.drawing, templates_.words);
        request({"space", sheet, {}});
      } catch (const std::exception& e) {
        print(e.what());
      }
    }
  }
  if (!plot_) return;
  auto& p = plotSet_;
  ImGui::SetNextWindowSize({1020 * ui_, 680 * ui_}, ImGuiCond_Appearing);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, {0.5f, 0.5f});
  if (ImGui::Begin("Plot", &plot_, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings)) {
    if (!escapeTaken && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::IsAnyItemActive() && ImGui::IsKeyPressed(ImGuiKey_Escape, false)) plot_ = false;
    const bool model = d().shown().empty();
    ImGui::BeginChild("l", {360 * ui_, -36 * ui_});
    const float w = 150 * ui_;
    if (model) {
      ImGui::SetNextItemWidth(w);
      if (ImGui::BeginCombo("Paper", p.paper.c_str())) { for (auto& q : kPapers) if (ImGui::Selectable(q.n, p.paper == q.n)) p.paper = q.n; if (ImGui::Selectable("Custom", p.paper == "Custom")) p.paper = "Custom"; ImGui::EndCombo(); }
      if (p.paper == "Custom") {
        numberField("Width, mm", p.customW, 80 * ui_);
        numberField("Height, mm", p.customH, 80 * ui_);
        p.customW = std::clamp(p.customW, 20.0, 5000.0), p.customH = std::clamp(p.customH, 20.0, 5000.0);
      } else {
        if (ImGui::RadioButton("Landscape", p.landscape)) p.landscape = true;
        ImGui::SameLine();
        if (ImGui::RadioButton("Portrait", !p.landscape)) p.landscape = false;
      }
      ImGui::SeparatorText("What to plot");
      ImGui::RadioButton("What is on screen", &p.what, 0);
      ImGui::RadioButton("Everything", &p.what, 1);
      if (ImGui::RadioButton("Window", p.what == 2)) { if (p.window.valid()) p.what = 2; else pickPlotWindow_ = true, plot_ = false, print("Specify the window to plot: click two corners."); }
      ImGui::SameLine();
      if (ImGui::SmallButton("Pick <")) pickPlotWindow_ = true, plot_ = false, print("Specify the window to plot: click two corners.");
      ImGui::SeparatorText("Scale");
      ImGui::Checkbox("Fit to paper", &p.fit);
      if (!p.fit) {
        ImGui::SetNextItemWidth(w);
        // The true scale: millimetres of the drawing for one on paper, whatever its unit is.
        const double one = draft::drawingMm(d().db.tables());
        std::string now = "1:" + formatLength(p.scale * one, 2, 3);
        if (ImGui::BeginCombo("##sc", now.c_str())) { for (double k : {1., 2., 5., 10., 20., 25., 50., 75., 100., 200., 250., 500., 1000., 2000., 5000.}) if (ImGui::Selectable(("1:" + formatLength(k, 2, 0)).c_str())) p.scale = k / one; ImGui::EndCombo(); }
        numberField("units per mm", p.scale, 80 * ui_);
        p.scale = std::max(1e-9, p.scale);
      }
      ImGui::Checkbox("Centre on the paper", &p.centre);
      if (!p.centre) { numberField("From left, mm", p.offX, 80 * ui_); numberField("From bottom, mm", p.offY, 80 * ui_); }
      ImGui::SeparatorText("Colours");
      ImGui::RadioButton("Colour", &p.style, 0);
      ImGui::SameLine();
      ImGui::RadioButton("Black", &p.style, 1);
      ImGui::SameLine();
      ImGui::RadioButton("Grey", &p.style, 2);
    } else {
      ImGui::Text("Sheet: %s", d().shown().c_str());
      auto j = plotJob(d().db, d().shown());
      ImGui::Text("%.0f x %.0f mm, full size, %s", j.width, j.height, j.colours.c_str());
      if (ImGui::Button("Page setup...")) pagesetup_ = true;
      ImGui::Spacing();
      if (ImGui::RadioButton("This sheet", p.what != 3)) p.what = 1;
      if (ImGui::RadioButton("Every sheet in one PDF", p.what == 3)) p.what = 3;
    }
    ImGui::Checkbox("Use line weights", &p.weights);
    ImGui::SeparatorText("Destination");
    ak::app::PrintDestination& dest = ak::app::printDestination();
    ak::app::destinationFields(dest, [&](const std::string& line) { print(line); });
    ImGui::EndChild();
    ImGui::SameLine();
    // Preview: the same pieces the PDF gets.
    ImGui::BeginChild("r", {0, -36 * ui_}, ImGuiChildFlags_Borders);
    auto pages = plotJobs();
    const PlotJob j = pages.empty() ? PlotJob{} : pages[0];
    ImVec2 o = ImGui::GetCursorScreenPos(), av = ImGui::GetContentRegionAvail();
    float k = std::min(av.x / float(j.width), (av.y - 20 * ui_) / float(j.height)) * 0.96f;
    ImVec2 a{o.x + (av.x - float(j.width) * k) / 2, o.y + 20 * ui_ + (av.y - 20 * ui_ - float(j.height) * k) / 2};
    if (k > 0 && !pages.empty() && !j.plotStyles.empty()) {
      // With a plot style table the preview is drawn from the page that prints.
      char key[256];
      std::snprintf(key, sizeof key, "%llu %s %g %g %g %g %d %d", (unsigned long long)d().db.change(), j.space.c_str(), j.width, j.height, j.scale, j.offX + j.offY, int(j.lineweights), int(j.centre));
      const std::string whole = std::string(key) + "|" + j.plotStyles + "|" + std::to_string(j.window.lo.x) + "," + std::to_string(j.window.hi.x) + "," + std::to_string(j.window.lo.y);
      if (whole != plotKey_) {
        plotKey_ = whole;
        try {
          draft::PlotJob q = j;
          q.cutMarks = false;
          plotPage_ = std::make_shared<layouts::Page>(draft::plotPage(d().db, q));
        } catch (const std::exception& e) {
          plotPage_ = nullptr;
          print(e.what());
        }
      }
      if (plotPage_) ak::app::drawPagePreview(ImGui::GetWindowDrawList(), *plotPage_, a, k);
    } else if (k > 0 && !pages.empty()) plotPreview(a, {float(j.width) * k, float(j.height) * k}, j);
    if (model) { auto m = modelPlot(d().db, j); 
      const double one = draft::drawingMm(d().db.tables());
      ImGui::TextDisabled("%.0f x %.0f mm, 1:%s", j.width, j.height, formatLength(one / m.mm, 2, 2).c_str());
    }
    else ImGui::TextDisabled("%s, page 1 of %d", j.space.c_str(), int(pages.size()));
    ImGui::EndChild();
    static bool show = true;
    if (ak::app::printer::available() && ak::app::printDestination().toPrinter) {
      if (ImGui::Button("Print", {120 * ui_, 0})) {
        try {
          d().db.updateFields(true);
          std::vector<layouts::Page> out;
          std::map<std::string, LayerId> layers;
          bool colour = false;
          for (auto& q : plotJobs()) {
            out.push_back(draft::plotPage(d().db, q, &layers));
            colour |= q.plotStyles.empty() ? q.colours == "Colour" : q.plotStyles != "monochrome" && q.plotStyles != "grayscale";
          }
          const auto name = str(u8(d().name).stem());
          const std::string said = ak::app::printer::print(out, name, ak::app::jobSettings(ak::app::printDestination(), colour));
          if (!said.empty()) print(said), ak::app::savePrintDestination(), plot_ = false;
        } catch (const std::exception& e) {
          print(e.what());
        }
      }
    } else if (ImGui::Button("Save PDF...", {120 * ui_, 0})) {
      std::string n = str(u8(d().name).stem()) + (model ? "" : "-" + d().shown()) + ".pdf";
      std::string f = saveFileDialog("Plot to PDF", {{"PDF", {"pdf"}}}, n);
      if (!f.empty()) { if (ending(f) != ".pdf") f += ".pdf"; if (plotPdf(f)) { if (show) openWithSystem(f); ak::app::savePrintDestination(); plot_ = false; } }
    }
    if (!(ak::app::printer::available() && ak::app::printDestination().toPrinter)) {
      ImGui::SameLine();
      ImGui::Checkbox("Open it afterwards", &show);
    }
    ImGui::SameLine(0, 24 * ui_);
    if (ImGui::Button("All sheets: 2D, 3D and BIM...")) plot_ = false, listAsked_ = true, host_.toModel();
  }
  ImGui::End();
}

std::optional<std::string> readText(const std::string& path) { return slurp(u8(path)); }
bool writeText(const std::string& path, const std::string& text) { return spill(u8(path), text); }
std::string ownFile(const std::string& name) { return str(ownFolder() / u8(name)); }

// ---- safety copies and settings ------------------------------------------------------------------------------------------

void DraftUi::autosave() {
  const double now = ImGui::GetTime();
  if (prefs_.autosaveMinutes <= 0 || ses().busy() || now - autosaved_ < prefs_.autosaveMinutes * 60.0) return;
  autosaved_ = now;
  rescue();
}
bool DraftUi::rescue() {
  bool any = false;
  fs::path dir = ownFolder() / "safety copies";
  std::error_code ec;
  fs::create_directories(dir, ec);
  for (auto& k : docs_) if (k->dirty()) any = spill(dir / u8(str(u8(k->name).stem()) + ".akd"), writeDrawing(k->db)) || any;
  return any;
}

// The list of words for SPELL comes with the app; words people add are kept beside their settings.
void DraftUi::keepWords() const {
  std::string t;
  std::vector<std::string> w(Speller::instance().learnt.begin(), Speller::instance().learnt.end());
  std::sort(w.begin(), w.end());
  for (auto& q : w) t += q + "\n";
  spill(ownFolder() / "my words.txt", t);
}
static std::string wordList() {
  if (auto own = slurp(ownFolder() / "my words.txt")) for (std::size_t i = 0; i < own->size();) {
    const std::size_t e = std::min(own->find('\n', i), own->size());
    if (e > i) Speller::instance().learn(own->substr(i, e - i));
    i = e + 1;
  }
  for (auto p : {programFolder() / ".." / "share" / AK_APP_SLUG / "words" / "english.txt", programFolder() / "words" / "english.txt"}) if (auto t = slurp(p)) return *t;
  return "";
}

void DraftUi::loadPrefs() {
  Speller::instance().source = wordList;
  // Working copies left by a run that ended badly go after a week.
  std::error_code ec;
  std::vector<fs::path> old;
  for (fs::directory_iterator i(ownFolder() / "work", ec), e; !ec && i != e; i.increment(ec)) {
    std::error_code e2;
    if (auto t = fs::last_write_time(i->path(), e2); !e2 && fs::file_time_type::clock::now() - t > std::chrono::hours(24 * 7)) old.push_back(i->path());
  }
  for (auto& f : old) fs::remove(f, ec);
  auto t = slurp(ownFolder() / "draft-settings.txt");
  if (!t) return;
  // Short forms of the user's own stand on lines that start with "alias".
  std::string plain;
  {
    std::istringstream all(*t);
    for (std::string l; std::getline(all, l);) {
      std::istringstream w(l);
      std::string tag, a, c;
      if (w >> tag && tag == "alias") { if (w >> a >> c) Commands::instance().alias(a, c); }
      else if (tag == "key") { if (w >> a) { std::getline(w >> std::ws, c); keys_[a] = c; } }
      else if (tag == "sheetSet") { std::getline(w >> std::ws, prefs_.sheetSet); }
      else plain += l + "\n";
    }
  }
  std::istringstream f(plain);
  std::string k;
  double v;
  auto& p = prefs_;
  bool newer = false;
  while (f >> k >> v) {
    if (k == "osnap") p.osnap = v != 0; else if (k == "ortho") p.ortho = v != 0; else if (k == "polar") p.polar = v != 0; else if (k == "otrack") p.otrack = v != 0; else if (k == "grid") p.grid = v != 0; else if (k == "snap") p.snap = v != 0;
    else if (k == "dyn") p.dyn = v != 0; else if (k == "lwt") p.lwt = v != 0; else if (k == "qp") p.qp = v != 0; else if (k == "rules") p.rules = v != 0; else if (k == "snapMask") p.snapMask = unsigned(v); else if (k == "snapVersion") newer = true; else if (k == "polarStep") p.polarStep = std::clamp(v, 1.0, 90.0);
    else if (k == "gridStep") p.gridStep = v; else if (k == "snapStep") p.snapStep = v; else if (k == "background") p.background = int(v) & 0xFFFFFF; else if (k == "crosshair") p.crosshair = float(std::clamp(v, 2.0, 100.0));
    else if (k == "pickbox") p.pickbox = float(std::clamp(v, 2.0, 20.0)); else if (k == "aperture") p.aperture = float(std::clamp(v, 4.0, 30.0)); else if (k == "gripSize") p.gripSize = float(std::clamp(v, 3.0, 12.0));
    else if (k == "commandLines") p.commandLines = std::clamp(int(v), 1, 20); else if (k == "properties") p.properties = v != 0; else if (k == "ribbon") p.ribbon = v != 0; else if (k == "drawTools") p.drawTools = v != 0; else if (k == "drawWidth") p.drawWidth = float(std::clamp(v, 40.0, 260.0)); else if (k == "wheelReverse") p.wheelReverse = v != 0;
    else if (k == "pickAdd") p.pickAdd = v != 0; else if (k == "dragSelectedOnly") p.dragSelectedOnly = v != 0; else if (k == "rightClickEnter") p.rightClickEnter = v != 0; else if (k == "autosaveMinutes") p.autosaveMinutes = std::clamp(int(v), 0, 120);
  }
  // Perpendicular was on by default once and pulled at every line it passed.
  if (const unsigned d0 = DraftPrefs{}.snapMask; !newer && p.snapMask == (d0 | unsigned(SnapPerpendicular))) p.snapMask = d0;
}
void DraftUi::savePrefs() const {
  auto& p = prefs_;
  std::ostringstream o;
  o << "snapVersion 2\nosnap " << p.osnap << "\northo " << p.ortho << "\npolar " << p.polar << "\notrack " << p.otrack << "\ngrid " << p.grid << "\nsnap " << p.snap << "\ndyn " << p.dyn << "\nlwt " << p.lwt << "\nqp " << p.qp << "\nrules " << p.rules << "\nsnapMask " << p.snapMask
    << "\npolarStep " << p.polarStep << "\ngridStep " << p.gridStep << "\nsnapStep " << p.snapStep << "\nbackground " << p.background << "\ncrosshair " << p.crosshair << "\npickbox " << p.pickbox << "\naperture " << p.aperture << "\ngripSize " << p.gripSize
    << "\ncommandLines " << p.commandLines << "\nproperties " << p.properties << "\nribbon " << p.ribbon << "\ndrawTools " << p.drawTools << "\ndrawWidth " << p.drawWidth << "\nwheelReverse " << p.wheelReverse << "\npickAdd " << p.pickAdd << "\ndragSelectedOnly " << p.dragSelectedOnly << "\nrightClickEnter " << p.rightClickEnter << "\nautosaveMinutes " << p.autosaveMinutes << "\n";
  for (auto& [k, c] : keys_) o << "key " << k << " " << c << "\n";
  for (auto& [a, c] : Commands::instance().own) o << "alias " << a << " " << c << "\n";
  if (!p.sheetSet.empty()) o << "sheetSet " << p.sheetSet << "\n";
  spill(ownFolder() / "draft-settings.txt", o.str());
}

}  // namespace ak::app
