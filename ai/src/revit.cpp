#include <akriti/ai/revit.hpp>

#include <akriti/ai/bim.hpp>
#include <akriti/ai/child.hpp>
#include <akriti/commands.hpp>
#include <akriti/link/lapin.hpp>
#include <akriti/version.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <random>
#include <stdexcept>

namespace ak::ai {
namespace {

namespace fs = std::filesystem;

#if defined(_WIN32)
constexpr const char* kReader = "design-studio-rvt.exe";
#else
constexpr const char* kReader = "design-studio-rvt";
#endif

std::string utf8(const fs::path& p) {
  const auto s = p.u8string();
  return {s.begin(), s.end()};
}

// A folder of its own for the IFC file, removed with it.
struct Folder {
  fs::path path;
  Folder() {
    std::random_device rd;
    path = fs::temp_directory_path() / ("design-studio-rvt-" + std::to_string(rd()) + std::to_string(rd()));
    fs::create_directories(path);
  }
  ~Folder() {
    std::error_code ec;
    fs::remove_all(path, ec);
  }
};

std::string plural(std::size_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

// The Revit file as IFC at `ifc`; returns what the reader said came in.
json read(const fs::path& file, const fs::path& ifc) {
  const std::string reader = revitReader();
  if (reader.empty()) throw std::runtime_error(std::string("this copy of " AK_APP_NAME " has no Revit reader (") + kReader + ")");
  std::string why;
  auto child = proc::Child::start(reader, {utf8(file), utf8(ifc)}, why);
  if (!child) throw std::runtime_error("the Revit reader did not start: " + why);
  child->closeInput();
  std::string line, said, refused;
  while (child->receive(line)) {
    if (line.rfind("SHILPI_RVT_ERROR ", 0) == 0) refused = line.substr(17);
    else if (line.rfind("SHILPI_RVT ", 0) == 0) said = line.substr(11);
  }
  const int code = child->wait();
  if (!refused.empty()) throw std::runtime_error(refused);
  const json result = json::parse(said, nullptr, false);
  if (code != 0 || !result.is_object()) throw std::runtime_error("the Revit reader stopped before it finished");
  return result;
}

// Makes the pipe, duct and cable segments that came in as shapes into Lapin's own MEP runs.
std::string toRuns(link::LapinEngine& lapin) {
  bool any = false;
  for (const json& n : json::parse(lapin.nodes())) {
    const std::string type = n.is_object() && n.contains("type") && n["type"].is_string() ? n["type"].get<std::string>() : std::string();
    any = any || type == "IfcPipeSegment" || type == "IfcDuctSegment" || type == "IfcCableSegment";
  }
  if (!any) return {};
  try {
    const json r = json::parse(lapin.call("doc.execute", json{{"command", "mep.convertToRuns"}, {"args", json::object()}}.dump()), nullptr, false);
    const std::size_t made = r.is_object() && r.contains("converted") ? r["converted"].size() : 0;
    const std::size_t kept = r.is_object() && r.contains("kept") ? r["kept"].size() : 0;
    std::string out = "\nPipes, ducts and cables made MEP runs you can edit: " + std::to_string(made);
    if (kept) out += ". Left as shapes: " + std::to_string(kept);
    return out;
  } catch (const std::exception& e) {
    return std::string("\nPipes and ducts stay as shapes: ") + e.what();
  }
}

std::string unquoted(std::string s) {
  while (!s.empty() && (s.back() == ' ' || s.back() == '"')) s.pop_back();
  while (!s.empty() && (s.front() == ' ' || s.front() == '"')) s.erase(s.begin());
  return s;
}

std::string ending(const fs::path& p) {
  std::string e = utf8(p.extension());
  std::transform(e.begin(), e.end(), e.begin(), [](unsigned char ch) { return char(std::tolower(ch)); });
  return e;
}

// A family as a part of the model: the engine reads the file itself.
std::string importFamily(link::LapinEngine& lapin, const fs::path& file) {
  const std::string full = utf8(fs::absolute(file));
  json made;
  try {
    made = json::parse(lapin.call("doc.execute", json{{"command", "revitfamily.import"}, {"args", {{"path", full}}}}.dump()), nullptr, false);
  } catch (const std::exception& e) {
    if (std::string(e.what()).find("Unknown command") != std::string::npos) throw std::runtime_error("this BIM add-on has no reader for Revit families; install the current one");
    throw;
  }
  auto list = [&](const char* key) {
    std::string out;
    if (made.is_object() && made.contains(key) && made[key].is_array())
      for (auto& x : made[key])
        if (x.is_string()) out += (out.empty() ? "" : ", ") + x.get<std::string>();
    return out;
  };
  if (!made.is_object() || !made.contains("id")) throw std::runtime_error("the BIM engine made no family of it");
  std::string out = "Revit family " + made.value("name", utf8(file.stem())) + (made.value("changed", false) ? " is changed in this project" : " is in this project") + ": sizes " + list("params");
  if (const std::string types = list("sizes"); !types.empty()) out += "\nIts types: " + types;
  if (made.contains("notes") && made["notes"].is_array())
    for (auto& n : made["notes"])
      if (n.is_string()) out += "\n  " + n.get<std::string>();
  return out + "\nPlace it in BIM with Studio > Place part; a door or a window goes into the wall you click.";
}

void importCommand(CommandContext& c) {
  std::unique_ptr<link::LapinEngine> lapin = link::commandEngine();
  if (!lapin) throw std::runtime_error("open the BIM screen first, so that Lapin is running");
  c.print(importRevit(*lapin, unquoted(c.text(0))));
  link::commandEngineChanged();
}

}  // namespace

std::string revitReader() {
  std::error_code ec;
  if (const char* named = std::getenv("SHILPI_RVT"); named && *named) return fs::exists(fs::u8path(named), ec) ? named : std::string();
  const fs::path own = fs::u8path(proc::ownProgram()).parent_path();
  std::vector<fs::path> places{own / kReader, own.parent_path() / kReader};
  if (const std::string bim = bimEngineFolder(); !bim.empty()) places.push_back(fs::u8path(bim) / kReader);
  for (auto& p : places)
    if (fs::is_regular_file(p, ec)) return utf8(p);
  return {};
}

bool isRevitFamily(const std::string& file) { return ending(fs::u8path(file)) == ".rfa"; }

std::string importRevit(link::LapinEngine& lapin, const std::string& file) {
  const fs::path from = fs::u8path(file);
  const std::string ext = ending(from);
  if (ext != ".rvt" && ext != ".rte" && ext != ".rfa") throw std::runtime_error("that is not a Revit project (.rvt or .rte) or family (.rfa)");
  std::error_code ec;
  if (!fs::is_regular_file(from, ec)) throw std::runtime_error("there is no file " + file);
  if (ext == ".rfa") return importFamily(lapin, from);

  Folder folder;
  const fs::path ifc = folder.path / "revit.ifc";
  const json said = read(from, ifc);
  std::ifstream in(ifc, std::ios::binary);
  const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (bytes.empty()) throw std::runtime_error("the Revit reader wrote nothing");

  const json made = json::parse(lapin.call("project.importIfc", json{{"data", link::base64(bytes.data(), bytes.size())},
                                                                    {"name", utf8(from.stem()) + ".ifc"},
                                                                    {"mode", "auto"},
                                                                    {"group", false}}
                                                                   .dump()),
                                nullptr, false);
  auto count = [&](const char* key) -> std::size_t {
    return made.is_object() && made.contains(key) && made[key].is_number() ? made[key].get<std::size_t>() : 0;
  };
  std::string out = "From " + utf8(from.filename()) + ": " + plural(said.value("levels", 0u), "level");
  if (said.contains("elements") && said["elements"].is_object())
    for (auto& [kind, n] : said["elements"].items())
      if (kind != "level" && n.is_number()) out += ", " + kind + " " + std::to_string(n.get<std::size_t>());
  out += "\nIn BIM: " + plural(count("recognized"), "element") + " you can edit, " + plural(count("references"), "shape") + " kept as they are";
  out += toRuns(lapin);
  if (said.contains("skipped") && said["skipped"].is_array() && !said["skipped"].empty()) {
    const json& left = said["skipped"];
    out += "\nWhat the reader left out or noted:";
    for (std::size_t i = 0; i < left.size() && i < 8; ++i)
      if (left[i].is_string()) out += "\n  " + left[i].get<std::string>();
    if (left.size() > 8) out += "\n  and " + std::to_string(left.size() - 8) + " more";
  }
  return out;
}

void registerRevitCommands() {
  static std::once_flag once;
  std::call_once(once, [] {
    CommandDef d;
    d.name = "ImportRVT";
    d.aliases = {"ImportRevit"};
    d.help = "Open a Revit project (.rvt) in the BIM model: levels, walls, floors, doors, pipes and ducts; or a Revit family (.rfa) as a part with its types and sizes";
    d.group = "BIM";
    d.persona = Persona::All;
    InputSpec file;
    file.kind = InputKind::Text;
    file.prompt = "Revit file";
    d.inputs = {file};
    d.run = importCommand;
    d.changesBim = true;
    CommandRegistry::instance().add(std::move(d));
  });
}

}  // namespace ak::ai
