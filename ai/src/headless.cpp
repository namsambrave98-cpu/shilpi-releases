#include <akriti/ai/headless.hpp>

#include <akriti/annotation.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/draft/files.hpp>
#include <akriti/io.hpp>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "toolbox_impl.hpp"

namespace ak::ai {

using namespace detail;
namespace fs = std::filesystem;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) {
  auto s = p.u8string();
  return {s.begin(), s.end()};
}
std::string slurp(const std::string& path) {
  std::ifstream f(u8(path), std::ios::binary);
  if (!f) throw ToolError("Could not read " + path);
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}
// Beside the target first, then moved over it: a failed save never leaves half a file.
void spill(const std::string& path, const std::string& text) {
  fs::path part = u8(path);
  part += ".part";
  std::ofstream f(part, std::ios::binary);
  f.write(text.data(), std::streamsize(text.size()));
  f.close();
  std::error_code ec;
  if (f) {
    fs::rename(part, u8(path), ec);
    if (ec) fs::remove(u8(path), ec), fs::rename(part, u8(path), ec);
    if (!ec) return;
  }
  fs::remove(part, ec);
  throw ToolError("Could not write " + path);
}

const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string pack(const std::string& s) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); i += 3) {
    const std::size_t n = std::min<std::size_t>(3, s.size() - i);
    std::uint32_t v = 0;
    for (std::size_t k = 0; k < 3; ++k) v = v << 8 | (k < n ? (unsigned char)s[i + k] : 0);
    for (std::size_t k = 0; k < 4; ++k) out += k <= n ? kBase64[v >> (18 - 6 * k) & 63] : '=';
  }
  return out;
}
std::string unpack(const std::string& s) {
  std::string out;
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    const char* at = c ? std::strchr(kBase64, c) : nullptr;
    if (!at) continue;
    v = v << 6 | std::uint32_t(at - kBase64);
    if ((bits += 6) >= 8) bits -= 8, out += char(v >> bits & 255);
  }
  return out;
}

}  // namespace

Headless::Headless() { fresh(); }
Headless::~Headless() = default;

std::string Headless::onDisk(const std::string& path) {
  std::error_code ec;
  const auto size = fs::file_size(u8(path), ec);
  if (ec) return {};
  const auto at = fs::last_write_time(u8(path), ec);
  return ec ? std::string() : std::to_string(size) + "/" + std::to_string((long long)at.time_since_epoch().count());
}

void Headless::fresh() {
  doc_ = Document();
  graph_.fromJson("");
  db_ = draft::MemDb();
  draft::blankDrawing(db_);
  db_.clearUndo();
  session_ = std::make_unique<draft::Session>(db_, [](const std::string&) {});
  links_ = {};
  path_.clear(), disk_.clear();
  original_.clear();
  extras_.clear();
  seen_ = saved_ = {doc_.contentCounter(), db_.change()};
}

void Headless::prepare() {
  const std::pair<std::uint64_t, std::uint64_t> now{doc_.contentCounter(), db_.change()};
  if (now == seen_) return;
  const std::string sp = std::exchange(db_.space, "");
  const auto r = onefile::sync(db_, doc_, links_, now.first != seen_.first ? onefile::Side::Model : onefile::Side::Drawing);
  db_.space = sp;
  for (auto& n : r.notes) remark(n);
  seen_ = {doc_.contentCounter(), db_.change()};
}

void Headless::load(const std::string& path) {
  const std::string e = extensionOf(path);
  if (e == "akr" || e == "ish") open(path);
  else if (draft::isDrawingFile(path)) openDrawing(path);
  else import(path);
  prepare();
}

void Headless::open(const std::string& path) {
  Document d;
  std::map<std::string, std::string> extras;
  io::fromAkrString(d, slurp(path), &extras);
  fresh();
  doc_ = std::move(d);
  if (auto i = extras.find("drawing"); i != extras.end()) {
    std::string why;
    if (!draft::readDrawing(i->second, db_, why)) throw ToolError("Its drawing could not be read: " + why);
    onefile::readLinks(links_, extras["links"], db_, doc_);
  }
  if (auto i = extras.find("source"); i != extras.end()) {
    // Written out only when a DWG or DXF is to be saved.
    extras_ = extras;
  }
  extras_.erase("drawing");
  extras_.erase("links");
  path_ = path, disk_ = onDisk(path);
  db_.file = path;
  session_->str["folder"] = str(u8(path).parent_path());
  annotation::setFileName(path);
  if (auto g = doc_.state().notes.find("akriti.graph"); g != doc_.state().notes.end()) graph_.fromJson(g->second);
  if (graph_.anyDirty()) graph_.evaluate(&doc_);
  doc_.clearUndo();
  db_.clearUndo();
  saved_ = {doc_.contentCounter(), db_.change()};
  seen_ = {0, 0};   // the two sides are matched once
}

void Headless::openDrawing(const std::string& path) {
  draft::MemDb db;
  draft::blankDrawing(db);
  std::string notes, copy;
  if (!draft::readDrawingFile(path, db, notes, &copy)) throw ToolError("Could not open " + path + ": " + notes);
  fresh();
  db_ = std::move(db);
  session_ = std::make_unique<draft::Session>(db_, [](const std::string&) {});
  original_ = copy;
  path_ = path, disk_ = onDisk(path);
  db_.file = path;
  session_->str["folder"] = str(u8(path).parent_path());
  annotation::setFileName(path);
  db_.clearUndo();
  remark(notes);
  saved_ = {doc_.contentCounter(), db_.change()};
  seen_ = {doc_.contentCounter(), 0};
}

void Headless::import(const std::string& path) {
  Transaction tx(doc_, std::string(kUndoMark) + "import " + str(u8(path).filename()));
  const auto r = io::importFile(doc_, path);
  for (auto& w : r.warnings) remark(w);
}

void Headless::write(const std::string& path) {
  const std::string e = extensionOf(path);
  if (!trusted() && !disk_.empty() && draft::sameName(path, path_))
    if (const std::string now = onDisk(path); !now.empty() && now != disk_)
      throw ToolError(path + " was changed by another program or AI session since it was opened here, so it was not saved over. Save under another name, or open it again");
  prepare();
  if (e != "akr" && e != "ish") {
    // Without the converter a DXF still holds the model's curves.
    if (draft::isDrawingFile(path) && (e != "dxf" || (draft::dwgReady() && !db_.order().empty()))) {
      const auto left = onefile::modelOnly(doc_, links_).size();
      exportDrawing(path);
      if (draft::sameName(path, path_)) disk_ = onDisk(path);
      if (left) remark("This format holds only the 2D drawing: " + std::to_string(left) + " 3D objects are not in it. An .ish file keeps both");
    } else exportTo(path, false);
    return;
  }
  db_.file = path;
  db_.updateFields(true);
  if (!graph_.nodes().empty()) doc_.setNote("akriti.graph", graph_.toJson());
  std::map<std::string, std::string> extras = extras_;
  extras["drawing"] = draft::writeDrawing(db_);
  extras["links"] = onefile::writeLinks(links_, db_);
  if (!original_.empty()) {
    const std::string bytes = slurp(original_);
    if (bytes.size() < 64u * 1024 * 1024) extras["source"] = pack(bytes), extras["sourceKind"] = "." + extensionOf(original_);
  }
  spill(path, io::fileText(path, io::toAkrString(doc_, extras)));
  path_ = path, disk_ = onDisk(path);
  annotation::setFileName(path);
  saved_ = seen_ = {doc_.contentCounter(), db_.change()};
}

std::string exportDrawingFile(draft::MemDb& db, const std::string& path, const std::string& openPath, const std::string& original) {
  db.updateFields(true);
  if (extensionOf(path) != "pdf") {
    std::string notes;
    if (!draft::writeDrawingFile(path, db, notes, original)) throw ToolError(notes);
    return notes;
  }
  // The model on one sheet; or the layouts, when one is open or only they hold something.
  std::vector<draft::PlotJob> pages;
  if (!db.space.empty() || db.orderOf("").empty()) {
    for (auto& l : db.tables().layouts) {
      if (db.space.empty() ? db.orderOf(l.name).empty() : l.name != db.space) continue;
      draft::PlotJob j;
      j.space = l.name, j.width = l.width, j.height = l.height, j.margin = l.margin, j.colours = l.plotStyle, j.unit = l.unit, j.ox = l.ox, j.oy = l.oy;
      pages.push_back(j);
    }
  } else pages.push_back({});
  if (pages.empty()) throw ToolError("The 2D drawing is empty");
  for (auto& j : pages) j.folder = str(u8(openPath).parent_path());
  spill(path, draft::plotPdf(db, pages));
  return {};
}

void Headless::exportDrawing(const std::string& path) {
  std::string from = original_, temp;
  if (from.empty() && extras_.count("source") && extensionOf(path) != "pdf") {
    std::error_code ec;
    temp = str(fs::temp_directory_path(ec) / ("akriti-source-" + std::to_string(reinterpret_cast<std::uintptr_t>(this)) + extras_["sourceKind"]));
    spill(temp, unpack(extras_["source"]));
    from = temp;
  }
  struct Clean {
    const std::string& p;
    ~Clean() {
      std::error_code ec;
      if (!p.empty()) fs::remove(u8(p), ec);
    }
  } clean{temp};
  remark(exportDrawingFile(db_, path, path_, from));
}

std::vector<std::uint8_t> Headless::picture(const PictureRequest& q) {
  if (!eye) throw ToolError("This build of " AK_APP_NAME " draws no 3D pictures without its window");
  return eye(doc_, q);
}

}  // namespace ak::ai
