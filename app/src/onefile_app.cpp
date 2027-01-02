// One program, one file. Every drawing tab has its own model; the drafting screen and the 3D screen are two
// looks at them. Saving, opening, closing and the change from one screen to the other are here.
#include "app.hpp"
#include "sculpt_state.hpp"
#include "materials_panel.hpp"
#include "file_dialog.hpp"
#include "reverse_panel.hpp"
#include "settings.hpp"

#include <akriti/work.hpp>
#include <akriti/units.hpp>
#include <akriti/annotation.hpp>
#include <akriti/draft/file.hpp>
#include <akriti/io.hpp>
#include <akriti/tessellate.hpp>

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace ak::app {

namespace fs = std::filesystem;
using onefile::Side;

namespace {

fs::path u8path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string u8text(const fs::path& p) {
  const auto s = p.u8string();
  return std::string(s.begin(), s.end());
}
std::string endingOf(const std::string& p) {
  std::string e = u8text(u8path(p).extension());
  for (auto& c : e) c = char(std::tolower((unsigned char)c));
  return e;
}
bool drawingFile(const std::string& ending) { return ending == ".dwg" || ending == ".dxf" || ending == ".akd"; }
bool modelFile(const std::string& ending) { return ending == ".3dm" || ending == ".ish" || ending == ".akr"; }

const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
std::string pack(const std::string& s) {
  std::string out;
  out.reserve((s.size() + 2) / 3 * 4);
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
  out.reserve(s.size() / 4 * 3);
  std::uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    const char* at = c ? std::strchr(kBase64, c) : nullptr;
    if (!at) continue;
    v = v << 6 | std::uint32_t(at - kBase64);
    bits += 6;
    if (bits >= 8) bits -= 8, out += char(v >> bits & 255);
  }
  return out;
}

bool writeWhole(const fs::path& path, const std::string& text) {
  fs::path part = path;
  part += ".part";
  {
    std::ofstream f(part, std::ios::binary);
    f.write(text.data(), std::streamsize(text.size()));
    f.close();
    if (!f) return false;
  }
  std::error_code ec;
  fs::rename(part, path, ec);
  if (ec) fs::remove(path, ec), fs::rename(part, path, ec);
  return !ec;
}
std::optional<std::string> readWhole(const fs::path& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return std::nullopt;
  std::ostringstream s;
  s << f.rdbuf();
  return s.str();
}

std::uint64_t hashOf(const std::string& path) {   // 0: not there
  const auto bytes = readWhole(u8path(path));
  if (!bytes) return 0;
  std::uint64_t h = 1469598103934665603ull;
  for (unsigned char c : *bytes) h = (h ^ c) * 1099511628211ull;
  return h ? h : 1;
}
std::string withEnding(const std::string& path, const char* ending) {
  fs::path p = u8path(path);
  p.replace_extension(ending);
  return u8text(p);
}
bool sameStem(const std::string& a, const std::string& b) { return draft::sameName(withEnding(a, ""), withEnding(b, "")); }
// A name beside `wanted` that no other file has.
std::string freeName(const std::string& wanted) {
  std::error_code ec;
  const fs::path p = u8path(wanted);
  if (!fs::exists(p, ec)) return wanted;
  for (int n = 1;; ++n) {
    const fs::path q = p.parent_path() / u8path(u8text(p.stem()) + " (3D" + (n > 1 ? " " + std::to_string(n) : "") + ")" + u8text(p.extension()));
    if (!fs::exists(q, ec)) return u8text(q);
  }
}

}  // namespace

// ---- the two sides of one drawing -----------------------------------------------------------

void App::switchProject(std::uint64_t key) {
  if (key == project_) return;
  sculptLeave(false);
  if (persona_ == Persona::Bim) bimPull();
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  analysisDoc_.reset();
  if (project_ && draft_->find(project_)) {
    auto p = std::make_unique<Project>();
    p->graph = graph_.nodes().empty() ? "" : graph_.toJson();
    p->savedGraph = savedGraph_;
    p->path = currentPath_;
    p->saved = savedChange_;
    p->links = std::move(links_);
    p->joined = joined_;
    p->files = std::move(files_);
    p->doc = std::move(doc_);
    shelved_[project_] = std::move(p);
  }
  std::unique_ptr<Project> p;
  if (auto it = shelved_.find(key); it != shelved_.end()) p = std::move(it->second), shelved_.erase(it);
  const bool fresh = !p;
  if (fresh) p = std::make_unique<Project>(), p->saved = p->doc.contentCounter();
  doc_ = std::move(p->doc);
  graph_.fromJson(p->graph);
  savedGraph_ = p->savedGraph;
  savedChange_ = p->saved;
  links_ = std::move(p->links);
  joined_ = p->joined;
  files_ = std::move(p->files);
  project_ = key;
  const Drawing* k = draft_->find(key);
  currentPath_ = k && !k->path.empty() ? k->path : p->path;
  annotation::setFileName(currentPath_);
  subSel_.clear();
  pointsOn_.clear();
  editPoints_.clear();
  cpSel_.clear();
  cpCache_.clear();
  cpDrag_.active = false;
  gumball_ = Gumball{};
  cageShown_ = {};
  grasshopper_->documentReplaced();
  reverse_->documentReplaced();
  seenFromAbove_.clear();
  for (auto& v : views_) v.fitPending = true;
}

void App::showProject(std::uint64_t key) {
  sculptLeave(false);
  if (persona_ == Persona::Draft) return draft_->select(key);
  joinSides(Side::Model);
  draft_->select(key);
  joinSides(Side::Drawing);
}

std::uint64_t App::shownProject() const { return persona_ == Persona::Draft ? draft_->current().key : project_; }

void App::withProject(std::uint64_t key, const std::function<void()>& f) {
  if (key == shownProject() || !draft_->find(key) || leaveProject_) return f();
  const std::uint64_t shown = draft_->current().key, was = project_;
  std::vector<bool> fit;
  for (auto& v : views_) fit.push_back(v.fitPending);
  auto analysis = std::exchange(analysisDoc_, nullptr);
  // The model being worked on and the one put away change places, with all that belongs to them. The nodes
  // go over as they are, not through text, so that nothing has to be worked out again.
  graph::Graph aside;
  aside.setPythonHook(graph_.pythonHook());
  std::uint64_t in = was;
  auto swapTo = [&](std::uint64_t to) {
    if (in == to) return;
    auto p = std::make_unique<Project>();
    p->savedGraph = std::move(savedGraph_), p->path = std::move(currentPath_), p->saved = savedChange_;
    p->links = std::move(links_), p->joined = joined_, p->files = std::move(files_);
    std::unique_ptr<Project> q;
    if (auto it = shelved_.find(to); it != shelved_.end()) q = std::move(it->second), shelved_.erase(it);
    else q = std::make_unique<Project>(), q->saved = q->doc.contentCounter();
    std::swap(graph_, aside);
    if (to == was) p->graph = aside.nodes().empty() ? "" : aside.toJson();   // the visitor's, put away as text again
    else graph_.fromJson(q->graph);
    p->doc = std::move(doc_);
    doc_ = std::move(q->doc);
    savedGraph_ = std::move(q->savedGraph), currentPath_ = std::move(q->path), savedChange_ = q->saved;
    links_ = std::move(q->links), joined_ = q->joined, files_ = std::move(q->files);
    if (const Drawing* k = draft_->find(to); k && !k->path.empty()) currentPath_ = k->path;
    shelved_[in] = std::move(p);
    in = project_ = to;
    annotation::setFileName(currentPath_);
  };
  leaveProject_ = [&, done = false]() mutable {
    if (std::exchange(done, true)) return;
    visiting_ = false;
    draft_->turnTo(shown);
    swapTo(was);
    analysisDoc_ = std::move(analysis);
    std::size_t i = 0;
    for (auto& v : views_) v.fitPending = fit[i++];
  };
  struct End {
    App& a;
    ~End() { a.leaveProject_(), a.leaveProject_ = nullptr; }
  } end{*this};
  visiting_ = true;
  draft_->turnTo(key);
  swapTo(key);
  f();
}

bool App::modelChanged(std::uint64_t key) const {
  if (key == project_) return unsaved();
  auto it = shelved_.find(key);
  if (it == shelved_.end()) return false;
  const Project& p = *it->second;
  return p.doc.contentCounter() != p.saved || p.graph != p.savedGraph;
}

bool App::projectDirty(std::uint64_t key) const {
  Drawing* k = draft_->find(key);
  return k && draft_->dirty(*k);
}

void App::joinSides(Side from) {
  if (from == Side::Drawing) {
    draft_->settle();
    switchProject(draft_->current().key);
  } else {
    if (!visiting_ && session_.status() == CommandSession::Status::Collecting) session_.cancel();
    if (draft_->find(project_)) draft_->select(project_);
    else switchProject(draft_->current().key);
  }
  Drawing* k = draft_->find(project_);
  if (!k) return;
  // Matching the two is no change of the person's: what was saved stays saved.
  const bool wasDirty = projectDirty(project_);
  const bool noModel = doc_.objectCount() == 0, noDrawing = k->db.orderOf("").empty();
  // The file is in one unit. A side that was just made takes the other's, and a unit changed in
  // the drawing (its UNITS window) renames the model's too: the numbers stay the same on both.
  const std::string now = k->db.tables().insunits;
  const auto seen = drawingUnits_.find(project_);
  if (noModel && !noDrawing) units::change(doc_, units::drawingUnit(now), false);
  else if (noDrawing && !noModel) units::changeDrawing(k->db, doc_.state().units, 1);
  else if (seen != drawingUnits_.end() && seen->second != now && units::drawingUnit(seen->second) == doc_.state().units)
    units::change(doc_, units::drawingUnit(now), false);
  drawingUnits_[project_] = k->db.tables().insunits;
  const auto r = onefile::sync(k->db, doc_, links_, from);
  if (!joined_) {
    // The side that was just made from the other has nothing to undo back to.
    if (noModel) doc_.clearUndo();
    if (noDrawing) k->db.clearUndo();
    joined_ = true;
  }
  if (!wasDirty) k->saved = k->db.change(), markSaved();
  for (auto& n : r.notes) print(n);
  if (r.model())
    for (auto& v : views_) v.fitPending = v.cam.kind != render::ViewKind::Top || v.fitPending;
}

void App::changeUnits(LengthUnit to, bool keepSize) {
  const LengthUnit from = doc_.state().units;
  if (session_.status() == CommandSession::Status::Collecting) session_.cancel();
  if (to == from) return print(std::string("The file is in ") + unitName(to) + " already");
  joinSides(persona_ == Persona::Draft ? Side::Drawing : Side::Model);
  try {
    units::change(doc_, to, keepSize);
    if (Drawing* k = draft_->find(project_)) units::changeDrawing(k->db, to, keepSize ? onefile::mmPerUnit(k->db) / unitToMm(to) : 1);
  } catch (const std::exception& e) {
    return print(e.what());
  }
  const double f = keepSize ? unitToMm(from) / unitToMm(to) : 1;
  if (f != 1)
    for (auto& v : views_) {   // the views go on looking at the same thing
      v.cam.target = v.cam.target * f;
      v.cam.distance *= f;
      v.cam.orthoHeight *= f;
      if (v.cam.customCPlane) v.cam.customCPlane->origin = v.cam.customCPlane->origin * f;
    }
  joinSides(persona_ == Persona::Draft ? Side::Drawing : Side::Model);
  print(std::string("The file is in ") + unitName(to) + " now; " + (keepSize ? "every size stayed the same" : "the numbers stayed, so sizes changed"));
}

void App::showFromAbove() {
  Drawing* k = draft_->find(project_);
  if (!k) return;
  const double mm = onefile::modelPerUnit(k->db, doc_);
  std::vector<std::pair<draft::P2, draft::P2>> all;
  decltype(seenFromAbove_) seen;
  constexpr std::size_t most = 300000;
  for (ObjectId id : onefile::modelOnly(doc_, links_)) {
    const ObjectPtr o = doc_.get(id);
    if (!o || !doc_.isVisible(*o) || o->shape.IsNull() || all.size() >= most) continue;
    auto it = seenFromAbove_.find(id);
    if (it == seenFromAbove_.end() || it->second.first != o->revision) {
      std::vector<std::pair<draft::P2, draft::P2>> lines;
      try {
        const DisplayMesh m = tessellate(o->shape);
        for (std::size_t i = 0; i + 5 < m.edgePoints.size(); i += 6) {
          const draft::P2 a{(m.origin.x + m.edgePoints[i]) / mm, (m.origin.y + m.edgePoints[i + 1]) / mm};
          const draft::P2 b{(m.origin.x + m.edgePoints[i + 3]) / mm, (m.origin.y + m.edgePoints[i + 4]) / mm};
          if (draft::dist(a, b) * mm > 1e-3) lines.push_back({a, b});   // upright edges are a dot from above
        }
      } catch (...) {
      }
      it = seen.insert_or_assign(id, std::make_pair(o->revision, std::move(lines))).first;
    } else {
      it = seen.insert_or_assign(id, std::move(it->second)).first;
    }
    all.insert(all.end(), it->second.second.begin(), it->second.second.end());
  }
  seenFromAbove_ = std::move(seen);
  static std::uint64_t revs = 0;
  const bool same = all.size() == k->above.size() &&
                    std::equal(all.begin(), all.end(), k->above.begin(), [](auto& a, auto& b) { return a.first == b.first && a.second == b.second; });
  if (!same) k->above = std::move(all), k->aboveRev = ++revs;
}

// ---- files --------------------------------------------------------------------------------

std::string App::akrText(Document& doc) { return io::toAkrString(doc, akrExtras()); }

std::map<std::string, std::string> App::akrExtras() {
  std::map<std::string, std::string> extras;
  if (Drawing* k = draft_->find(project_)) {
    extras["drawing"] = draft::writeDrawing(k->db);
    extras["links"] = onefile::writeLinks(links_, k->db);
    // The DWG or DXF it came from, so that a later DWG keeps what Akriti does not show.
    if (!k->source.empty())
      if (auto bytes = readWhole(u8path(k->source)); bytes && bytes->size() < 64u * 1024 * 1024)
        extras["source"] = pack(*bytes), extras["sourceKind"] = endingOf(k->source);
  }
  return extras;
}

bool App::writeDrawingFile(const std::string& path) {
  draft_->select(project_);
  if (!draft_->saveTo(path)) return false;
  files_.drawing = path;
  files_.drawingHash = hashOf(path);
  files_.drawingAt = draft_->current().db.change();
  return true;
}

bool App::writeModelFile(const std::string& path) {
  Drawing* k = draft_->find(project_);
  if (!k) return false;
  try {
    k->db.file = path;
    k->db.updateFields(true);
    if (!graph_.nodes().empty()) doc_.setNote("akriti.graph", graph_.toJson());
    if (endingOf(path) != ".3dm") {
      if (!writeWhole(u8path(path), io::fileText(path, akrText(doc_)))) throw std::runtime_error("could not write " + path);
    } else {
      std::map<std::string, std::string> extras{{"doc", akrText(doc_)}};
      // The .dwg that goes with it, as it is now: opening either one brings up both.
      if (!files_.drawing.empty() && files_.drawingHash)
        extras["drawingName"] = u8text(u8path(files_.drawing).filename()), extras["drawingHash"] = std::to_string(files_.drawingHash);
      const std::string part = path + ".part";
      io::save3dm(doc_, part, extras);
      std::error_code ec;
      const fs::path to = u8path(path);
      if (fs::exists(to, ec)) {
        // A file Rhino saved last may hold things Akriti does not read: keep it as it was.
        if (io::read3dmExtras(path).empty())
          if (const fs::path keep = u8path(withEnding(path, "") + " original.3dm"); !fs::exists(keep, ec)) {
            fs::copy_file(to, keep, ec);
            if (ec) throw std::runtime_error("the original could not be copied first, so it was left alone");
            print("The file as it was is kept as " + u8text(keep.filename()) + ".");
          }
        // .3dmbak, as Rhino does. Removed first: copying over a file fails in the Windows build.
        fs::remove(u8path(path + "bak"), ec);
        fs::copy_file(to, u8path(path + "bak"), ec);
      }
      fs::rename(u8path(part), to, ec);
      if (ec) fs::remove(to, ec), fs::rename(u8path(part), to, ec);
      if (ec) throw std::runtime_error("could not write " + path + ". Is it open in another program?");
    }
    files_.model = path;
    files_.modelHash = hashOf(path);
    return true;
  } catch (const std::exception& e) {
    std::error_code ec;
    fs::remove(u8path(path + ".part"), ec);
    print(std::string("Save failed: ") + e.what());
    return false;
  }
}

bool App::changedOnDisk(const std::string& path) const {
  const std::string& mine = files_.model;
  const auto had = draft::sameName(mine, path) ? files_.modelHash : draft::sameName(files_.drawing, path) ? files_.drawingHash : 0;
  if (!had) return false;
  const auto now = hashOf(path);
  return now && now != had;
}

bool App::writeProject(const std::string& path) {
  Drawing* k = draft_->find(project_);
  if (!k) return false;
  const std::string ending = endingOf(path);
  const bool toDrawing = drawingFile(ending);
  // A new name is a new piece of work: the other file keeps the old one.
  const std::string& mine = toDrawing ? files_.drawing : files_.model;
  std::string& other = toDrawing ? files_.model : files_.drawing;
  const std::string before = mine.empty() ? other : mine;
  if (!before.empty() && !sameStem(before, path)) other.clear();
  const bool threeD = !onefile::modelOnly(doc_, links_).empty() || !graph_.nodes().empty() || doc_.bimModel();
  bool whole = true;   // everything there is, is on disk
  // Said on the screen that saved.
  auto tell = [&](const std::string& m) {
    print(m);
    if (persona_ == Persona::Draft) draft_->print(m);
  };
  if (toDrawing) {
    if (!writeDrawingFile(path)) return false;
    // The 3D file goes along, and is made when there is something a drawing cannot hold.
    if (files_.model.empty() && threeD) files_.model = freeName(withEnding(path, ".3dm")), files_.modelHash = 0;
    if (!files_.model.empty()) {
      std::string to = files_.model;
      if (files_.modelHash && hashOf(to) && hashOf(to) != files_.modelHash) {
        tell(u8text(u8path(to).filename()) + " was changed by another program, so it is left as it is.");
        to = freeName(to);
      }
      if (writeModelFile(to)) {
        if (threeD) tell("The 3D objects are saved in " + u8text(u8path(to).filename()) + ".");
      } else {
        whole = !threeD;
      }
    }
  } else {
    // The drawing file first, so that the 3D file can record it.
    if (!files_.drawing.empty() && k->db.change() != files_.drawingAt) {
      const std::string name = u8text(u8path(files_.drawing).filename());
      if (const auto now = hashOf(files_.drawing); now && files_.drawingHash && now != files_.drawingHash)
        tell(name + " was changed by another program, so it is left as it is."), files_.drawing.clear();
      else if (!writeDrawingFile(files_.drawing))
        tell(name + " could not be updated; the drawing is still kept inside the 3D file.");
    }
    if (!writeModelFile(path)) return false;
  }
  const std::string shown = path;
  k->path = shown;
  k->name = u8text(u8path(shown).filename());
  k->folder = u8text(u8path(shown).parent_path());
  k->session.str["folder"] = k->folder;
  k->db.file = shown;
  currentPath_ = shown;
  annotation::setFileName(shown);
  annotation::refresh(doc_);
  if (whole) k->saved = k->db.change(), markSaved();
  if (!toDrawing) print("Saved " + k->name);
  return whole;
}

bool App::saveDocument(bool saveAs) {
  sculptKeep(true);
  if (persona_ == Persona::Bim) bimPull();
  joinSides(persona_ == Persona::Draft ? Side::Drawing : Side::Model);
  Drawing* k = draft_->find(project_);
  if (!k) return false;
  // The 3D side saves a Rhino file, the drafting side a DWG.
  const bool drafting = persona_ == Persona::Draft;
  const std::string mine = drafting ? files_.drawing : files_.model;
  // Saving runs beside the window too, but is never stopped half way.
  auto write = [&](const std::string& to) {
    bool whole = false;
    work::run("Saving " + u8text(u8path(to).filename()), [&] { whole = writeProject(to); }, work::Stop::No);
    return whole;
  };
  if (!saveAs && !mine.empty()) return write(mine);
  const FileFilter rhino{"Rhino 7 and newer", {"3dm"}}, akr{AK_APP_NAME, {"ish"}}, older{AK_APP_NAME " 0.6.3 and older", {"akr"}}, dwg{"AutoCAD and GstarCAD 2018 drawing", {"dwg"}},
      dxf{"DXF", {"dxf"}};
  const std::vector<FileFilter> filters = drafting ? std::vector<FileFilter>{dwg, dxf, rhino, akr, older} : std::vector<FileFilter>{rhino, akr, older, dwg, dxf};
  // A file with a BIM model is offered as .ish, the one kind made to hold it.
  const char* ending = drafting ? ".dwg" : doc_.bimModel() ? ".ish" : ".3dm";
  const std::string from = !mine.empty() ? mine : !files_.model.empty() ? files_.model : !files_.drawing.empty() ? files_.drawing : currentPath_;
  const std::string start = !from.empty() ? withEnding(from, ending)
                                          : (k->name.rfind("Drawing", 0) == 0 ? std::string("untitled") : u8text(u8path(k->name).stem())) + ending;
  std::string to = saveFileDialog("Save", filters, start);
  if (to.empty()) {
    if (!nativeDialogsAvailable()) print("No file dialog on this system, so there is nowhere to save to");
    return false;
  }
  if (const std::string e = endingOf(to); !modelFile(e) && !drawingFile(e)) to += ending;
  return write(to);
}

void App::openFile(const std::string& path, bool importing) {
  sculptLeave(false);
  if (!importing && persona_ != Persona::Draft && materialsUi_->dropPicture(path)) return;
  const std::string ending = endingOf(path);
  // Import on the 3D side brings a .3dm or a drawing into the open file; everything else here opens as its own.
  const bool into = importing && persona_ != Persona::Draft && (ending == ".3dm" || DraftUi::handles(path));
  if (!into && (ending == ".akr" || ending == ".ish" || (ending == ".3dm" && !importing) || DraftUi::handles(path))) {
    for (auto key : draft_->drawings()) {
      Drawing* k = draft_->find(key);
      const WorkFiles* f = key == project_ ? &files_ : shelved_.count(key) ? &shelved_[key]->files : nullptr;
      auto same = [&](const std::string& p) { return !p.empty() && draft::sameName(p, path); };
      if (k && (same(k->path) || (f && (same(f->model) || same(f->drawing))))) {   // it is open already
        draft_->select(key);
        if (persona_ != Persona::Draft) switchProject(key), joinSides(Side::Drawing);
        return;
      }
    }
    auto go = [this, path] {
      if (openProject(path, persona_ != Persona::Draft)) startupDue_ = true, isoSeen_ = doc_.lastCreated();  // Options > General
    };
    // On the 3D side one file is open at a time: ask about the one that gives way.
    if (persona_ != Persona::Draft) askFor({project_}, go);
    else go();
    return;
  }
  // Anything else is brought into the file being worked on.
  const bool drafting = persona_ == Persona::Draft;
  if (drafting) joinSides(Side::Drawing);
  loadFile(path, false);
  if (drafting) joinSides(Side::Model), showFromAbove();
}

bool App::openProject(const std::string& path, bool replace) {
  const std::uint64_t old = project_;
  bool untouched = false;
  if (draft_->drawings().size() == 1) {
    Drawing& only = draft_->current();
    untouched = only.path.empty() && !draft_->dirty(only);
  }
  std::uint64_t key = 0;
  std::string ending = endingOf(path), from = path;
  // A .dwg saved together with a .3dm comes up with its 3D objects, if neither has been changed since.
  if (drawingFile(ending)) {
    const std::string beside = withEnding(path, ".3dm");
    std::error_code ec;
    if (fs::exists(u8path(beside), ec)) {
      auto x = io::read3dmExtras(beside);
      if (x.count("drawingName") && draft::sameName(x["drawingName"], u8text(u8path(path).filename())) &&
          x["drawingHash"] == std::to_string(hashOf(path)))
        from = beside;
    }
  }
  const std::string kind = endingOf(from);
  if (modelFile(kind)) {
    Document fresh;
    std::map<std::string, std::string> extras;
    std::unique_ptr<Drawing> k;
    bool hasDrawing = false;
    WorkFiles files;
    try {
      work::run("Opening " + u8text(u8path(path).filename()), [&] {
      std::map<std::string, std::string> packed;
      if (kind == ".3dm") packed = io::read3dmExtras(from);
      if (kind == ".3dm" && !packed.count("doc")) {
        // A file from Rhino, or from Akriti and saved by Rhino since: its geometry is what counts.
        const auto r = io::import3dm(fresh, from);
        for (auto& w : r.warnings) print("  " + w);
      } else {
        std::optional<std::string> text;
        if (kind == ".3dm") text = std::move(packed["doc"]);
        else text = readWhole(u8path(from));
        if (!text) throw std::runtime_error("it could not be read");
        io::fromAkrString(fresh, *text, &extras);
      }
      fresh.clearUndo();
      k = draft_->blank(u8text(u8path(path).filename()));
      if (auto d = extras.find("drawing"); d != extras.end()) {
        std::string why;
        if (!draft::readDrawing(d->second, k->db, why)) throw std::runtime_error("its drawing could not be read: " + why);
        hasDrawing = true;
      }
      if (auto s = extras.find("source"); s != extras.end()) {
        std::error_code ec;
        const fs::path keep = fs::temp_directory_path(ec) / ("akriti-source-" + std::to_string(reinterpret_cast<std::uintptr_t>(k.get())) + "-" +
                                                            std::to_string(std::uint64_t(glfwGetTime() * 1000)) + extras["sourceKind"]);
        if (!ec && writeWhole(keep, unpack(s->second))) k->source = u8text(keep);
      }
      files.model = from;
      files.modelHash = hashOf(from);
      // The drawing file saved with it, if it is still as it was left.
      std::string twin = from == path ? std::string() : path;
      if (twin.empty() && packed.count("drawingName")) {
        const std::string beside = u8text(u8path(from).parent_path() / u8path(packed["drawingName"]).filename());
        if (packed["drawingHash"] == std::to_string(hashOf(beside))) twin = beside;
      }
      if (!twin.empty()) files.drawing = twin, files.drawingHash = hashOf(twin);
      });
    } catch (const work::Cancelled&) {
      print("Opening " + u8text(u8path(path).filename()) + " was cancelled");
      return false;
    } catch (const std::exception& e) {
      print("Could not open " + u8text(u8path(path).filename()) + ": " + e.what());
      return false;
    }
    k->path = path;
    k->folder = u8text(u8path(path).parent_path());
    k->session.str["folder"] = k->folder;
    k->db.file = path;
    k->db.clearUndo();
    draft_->attachLinked(*k);
    k->saved = k->db.change();
    files.drawingAt = k->db.change();
    Drawing& drawing = *k;
    key = draft_->add(std::move(k));
    switchProject(key);
    doc_ = std::move(fresh);
    files_ = std::move(files);
    currentPath_ = path;
    auto g = doc_.state().notes.find("akriti.graph");
    graph_.fromJson(g != doc_.state().notes.end() ? g->second : "");
    if (!graph_.nodes().empty()) showNodes_ = true;
    grasshopper_->documentReplaced();
    reverse_->documentReplaced();
    annotation::setFileName(path);
    annotation::refresh(doc_);
    if (graph_.anyDirty()) graph_.evaluate(&doc_);  // running its nodes is no change to save
    links_ = {};
    joined_ = false;
    if (hasDrawing) onefile::readLinks(links_, extras["links"], drawing.db, doc_), joined_ = !links_.items.empty() || (drawing.db.orderOf("").empty() && doc_.objectCount() == 0);
    markSaved();
    print("Opened " + drawing.name + ": " + doc_.summary());
    if (persona_ == Persona::Draft) joinSides(Side::Model), showFromAbove();
    files_.drawingAt = drawing.db.change();   // matching the two sides is no reason to rewrite a .dwg
  } else {
    if (!draft_->open(path)) return false;
    key = draft_->current().key;
    switchProject(key);
    files_ = {};
    files_.drawing = path;
    files_.drawingHash = hashOf(path);
    files_.drawingAt = draft_->current().db.change();
    currentPath_ = path;
    annotation::setFileName(path);
    markSaved();
    if (persona_ != Persona::Draft) joinSides(Side::Drawing);
  }
  if ((replace || untouched) && old != key) dropProject(old);
  zoomExtentsAll();
  return true;
}

void App::dropProject(std::uint64_t key) {
  if (key == project_) project_ = 0;
  draft_->remove(key);
  shelved_.erase(key);
  if (sculpt_) std::erase_if(sculpt_->resting, [&](auto& r) { return r.project == key; });
  for (auto it = shelved_.begin(); it != shelved_.end();)
    it = draft_->find(it->first) ? std::next(it) : shelved_.erase(it);
  if (!project_) switchProject(draft_->current().key);
}

void App::freshProject() {
  const std::uint64_t old = project_;
  switchProject(draft_->fresh());
  currentPath_.clear();
  files_ = {};
  markSaved();
  dropProject(old);
}

void App::closeTab(std::uint64_t key) {
  askFor({key}, [this, key] {
    const bool shown = key == draft_->current().key;
    dropProject(key);
    if (persona_ == Persona::Draft && shown) joinSides(Side::Drawing), showFromAbove();
  });
}

// ---- unsaved work -------------------------------------------------------------------------

void App::askFor(std::vector<std::uint64_t> drawings, std::function<void()> then) {
  sculptKeep(true);
  if (persona_ == Persona::Bim) bimPull();  // what Lapin holds counts as unsaved work too
  unsavedAsk_.clear();
  if (!scripted_)
    for (auto key : drawings)
      if (projectDirty(key)) unsavedAsk_.push_back(key);
  if (unsavedAsk_.empty()) {
    asked_ = nullptr;
    return then();
  }
  draft_->settle();
  asked_ = std::move(then);
}

void App::askThen(std::function<void()> then) {
  askFor({persona_ == Persona::Draft ? draft_->current().key : project_}, std::move(then));
}

// Close Akriti: each drawing with unsaved work, on either side, is asked about once.
void App::requestQuit() {
  if (inAi_) return void(quitLater_ = true);   // pressed while an AI's step waits for the Sketch page: its end comes first
  askFor(draft_->drawings(), [this] { leaveWhenWritten(); });
}

void App::restartToUpdate() {
  askFor(draft_->drawings(), [this] { leaveWhenWritten([this] { updates_.arm(); }); });
}

void App::savePrompt() {
  if (!asked_) return;
  while (!unsavedAsk_.empty() && !projectDirty(unsavedAsk_.front())) unsavedAsk_.pop_front();
  int answer = 0;
  if (!unsavedAsk_.empty()) {
    const std::uint64_t key = unsavedAsk_.front();
    Drawing& k = *draft_->find(key);
    // Show what is asked about, on the screen that is up.
    if (draft_->current().key != key) draft_->select(key);
    if (persona_ != Persona::Draft && project_ != key) joinSides(Side::Drawing);
    const char* id = "Save changes?##one";
    if (!ImGui::IsPopupOpen(id)) ImGui::OpenPopup(id);
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, {0.5f, 0.5f});
    if (!ImGui::BeginPopupModal(id, nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings)) return;
    ImGui::Text("Save changes to %s?", k.name.c_str());
    ImGui::Spacing();
    const ImVec2 size{95 * ImGui::GetFontSize() / 13.0f, 0};
    if (ImGui::Button("Save", size)) answer = 1;
    ImGui::SameLine();
    if (ImGui::Button("Don't save", size)) answer = 2;
    ImGui::SameLine();
    if (ImGui::Button("Cancel", size) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) answer = 3;
    // A save that was called off or failed leaves the question up.
    if (answer == 1 && !saveDocument(false)) answer = 0;
    if (answer) ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
    if (!answer) return;
    if (answer == 3) {
      unsavedAsk_.clear();
      asked_ = nullptr;
      return;
    }
    unsavedAsk_.pop_front();
    if (!unsavedAsk_.empty()) return;
  }
  auto then = std::exchange(asked_, nullptr);
  then();
}

// ---- the change from one screen to the other ---------------------------------------------------

int App::viewOfKind(render::ViewKind kind) const {
  for (int i = 0; i < 4; ++i)
    if (views_[std::size_t(i)].cam.kind == kind) return i;
  return -1;
}

// The camera looking straight down at what the drafting screen shows.
render::Camera App::fromAbove(const render::Camera& like, double height) const {
  render::Camera c = like;
  c.kind = render::ViewKind::Perspective;
  c.parallel = false;
  c.customCPlane.reset();
  c.yawDeg = -90;
  c.pitchDeg = 89.9;
  c.rollDeg = 0;
  c.distance = std::max(1e-3, height / 2 / std::tan(c.fovYDeg * 3.14159265358979323846 / 360));
  return c;
}

void App::changeScreen(Persona p) {
  leaveSketch();
  if (p == persona_) return;
  const bool to2d = p == Persona::Draft, from2d = persona_ == Persona::Draft;
  if (scripted_ || (!to2d && !from2d)) return setPersona(p);
  turn_.reset();
  const int persp = viewOfKind(render::ViewKind::Perspective);
  const int top = viewOfKind(render::ViewKind::Top);
  if (from2d) {
    const auto f = draft_->framing();
    setPersona(p);
    if (!f || persp < 0 || p == Persona::Bim) return;
    const Drawing* k = draft_->find(project_);
    const double mm = k ? onefile::modelPerUnit(k->db, doc_) : 1;
    const Vec3 at{f->center.x * mm, f->center.y * mm, 0};
    if (top >= 0) {   // the Top view shows the same place at the same size
      auto& cam = views_[std::size_t(top)].cam;
      cam.target = at;
      cam.orthoHeight = f->height * mm;
      views_[std::size_t(top)].fitPending = false;
    }
    Turn t;
    t.view = persp, t.was = maximized_;
    t.from = fromAbove(views_[std::size_t(persp)].cam, f->height * mm);
    t.from.target = at;
    turn_ = t;
    maximized_ = persp;
    activeView_ = persp;
  } else {
    if (persp < 0 || (maximized_ >= 0 && maximized_ != persp) || views_[std::size_t(persp)].size.y < 8) return setPersona(p);
    const Vec3 at = top >= 0 ? views_[std::size_t(top)].cam.target : views_[std::size_t(persp)].cam.target;
    const double height = top >= 0 ? views_[std::size_t(top)].cam.orthoHeight : views_[std::size_t(persp)].cam.distance;
    Turn t;
    t.view = persp, t.was = maximized_;
    t.from = views_[std::size_t(persp)].cam;
    t.to = fromAbove(t.from, height);
    t.to.target = {at.x, at.y, 0};
    t.then = p;
    t.ready = true;
    t.start = ImGui::GetTime();
    turn_ = t;
    maximized_ = persp;
    activeView_ = persp;
  }
}

void App::turnCamera(ViewPanel& v, int index) {
  if (!turn_ || turn_->view != index) return;
  Turn& t = *turn_;
  if (!t.ready) {
    if (v.fitPending) return;
    t.to = v.cam, t.ready = true, t.start = ImGui::GetTime();
  }
  lastActive_ = ImGui::GetTime();
  const double u = std::clamp((ImGui::GetTime() - t.start) / 0.45, 0.0, 1.0);
  const double s = u * u * (3 - 2 * u);
  auto mix = [&](double a, double b) { return a + (b - a) * s; };
  render::Camera c = t.to;
  c.kind = render::ViewKind::Perspective;
  c.parallel = false;
  double turnBy = std::remainder(t.to.yawDeg - t.from.yawDeg, 360.0);
  c.yawDeg = t.from.yawDeg + turnBy * s;
  c.pitchDeg = mix(t.from.pitchDeg, t.to.pitchDeg);
  c.distance = std::exp(mix(std::log(std::max(1e-3, t.from.distance)), std::log(std::max(1e-3, t.to.distance))));
  c.target = t.from.target + (t.to.target - t.from.target) * s;
  c.rollDeg = mix(t.from.rollDeg, t.to.rollDeg);
  v.cam = c;
}

// At the start of a frame: end a turn that is over, and change screen if it was on the way to one.
void App::finishTurn() {
  if (!turn_ || !turn_->ready || ImGui::GetTime() - turn_->start < 0.45) return;
  const Turn t = *turn_;
  turn_.reset();
  auto& v = views_[std::size_t(t.view)];
  v.cam = t.then ? t.from : t.to;   // going to 2D, the view is left as it was for the way back
  maximized_ = t.was;
  if (!t.then) return;
  const auto top = viewOfKind(render::ViewKind::Top);
  const Vec3 at = t.to.target;
  const double height = top >= 0 ? views_[std::size_t(top)].cam.orthoHeight : 0;
  setPersona(*t.then);
  const Drawing* k = draft_->find(project_);
  if (k && height > 0) {
    const double mm = onefile::modelPerUnit(k->db, doc_);
    draft_->frameTo({at.x / mm, at.y / mm}, height / mm);
  }
}

}  // namespace ak::app
