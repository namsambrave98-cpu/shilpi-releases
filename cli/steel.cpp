// `steel` verbs: thin wrappers over the Structural commands and script calls, for a build
// machine or a terminal. The model file is written only when -o or --in-place asks.
#include "script.hpp"

#include <akriti/ai/toolbox.hpp>
#include <akriti/steel/numbering.hpp>
#include <akriti/steel/report.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace ak::cli {

using ai::json;
namespace fs = std::filesystem;

namespace {

fs::path path(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string jsText(const std::string& s) { return json(s).dump(-1, ' ', false, json::error_handler_t::replace); }

const char* const kUsage =
    "steel verbs (lengths in mm):\n"
    "  steel check <file> [--json]                     joints and marks that need a look; exit code 1 if any\n"
    "  steel number <file> (-o <out> | --in-place)     give equal pieces the same mark\n"
    "  steel drawings <file> --out <folder> [--types W,A,J,G] [--to pdf|dxf|svg|png]\n"
    "  steel nc <file> --out <folder>                  DSTV .nc1 cutting file per part mark\n"
    "  steel dxf <file> --out <folder>                 one DXF outline per plate mark\n"
    "  steel report <file> <kind> [--to csv] [--out <file>]\n"
    "      kinds: assembly, assemblyparts, part, material, bolt, weld, connection, drawing\n"
    "  steel components [words]     steel component <number>\n"
    "  --overwrite writes into a folder that already has files, or over a report file\n";

json call(ai::ToolBox& box, const std::string& code) {
  return box.call("run_script", {{"code", code}}, {AK_APP_SLUG "-cli", "", false}).data;
}

}  // namespace

int steel(const std::vector<std::string>& a, const std::vector<std::string>& out, bool asJson, bool inPlace) {
  std::vector<std::string> words;
  std::string folder, to, types = "W,A,J,G";
  bool overwrite = false;
  for (std::size_t i = 1; i < a.size(); ++i) {
    auto value = [&]() -> const std::string& {
      if (i + 1 >= a.size()) throw std::runtime_error(a[i] + " needs a value");
      return a[++i];
    };
    if (a[i] == "--out") folder = value();
    else if (a[i] == "--to") to = value();
    else if (a[i] == "--types") types = value();
    else if (a[i] == "--overwrite") overwrite = true;
    else if (a[i].rfind("--", 0) == 0) throw std::runtime_error("steel has no option " + a[i]);
    else words.push_back(a[i]);
  }
  if (words.empty()) {
    std::cout << kUsage;
    return 2;
  }
  const std::string verb = words[0];
  ai::Headless h;
  setUp(h);
  h.print = {};
  ai::ToolBox box(h);
  if (verb == "components" || verb == "component") {
    std::string q;
    for (std::size_t i = 1; i < words.size(); ++i) q += (q.empty() ? "" : " ") + words[i];
    if (verb == "component" && (q.empty() || q.find_first_not_of("0123456789") != std::string::npos))
      throw std::runtime_error("steel component takes a number, like 144");
    const json r = call(box, verb == "component" ? "steel.component(" + q + ")" : "steel.components(" + jsText(q) + ")");
    std::cout << r["result"].dump(asJson ? -1 : 2) << "\n";
    return 0;
  }
  static const char* const kVerbs[] = {"check", "number", "drawings", "nc", "dxf", "report"};
  if (std::find(std::begin(kVerbs), std::end(kVerbs), verb) == std::end(kVerbs)) throw std::runtime_error("steel has no \"" + verb + "\"\n" + kUsage);
  if (words.size() < 2) throw std::runtime_error("steel " + verb + " needs a model file");
  const std::string file = words[1];
  if (!out.empty() && inPlace) throw std::runtime_error("give -o or --in-place, not both");
  h.load(file);
  const bool was = steel::numbered(h.doc());
  // Keeps the old file beside the new one, as -o over -i does.
  auto save = [&] {
    for (const std::string& o : out) {
      std::error_code ec;
      if (fs::equivalent(path(o), path(file), ec) && !ec)
        throw std::runtime_error(o + " is the file it came from. Give another name, or use --in-place; the old one is then kept as .bak");
      write(h, o, "");
    }
    if (inPlace) {
      auto bak = path(file);
      bak.replace_extension(".bak");
      fs::copy_file(path(file), bak, fs::copy_options::overwrite_existing);
      write(h, file, "");
    }
  };
  auto freshFolder = [&] {
    if (folder.empty()) throw std::runtime_error("steel " + verb + " needs --out <folder>");
    std::error_code ec;
    if (!overwrite && fs::is_directory(path(folder), ec) && !fs::is_empty(path(folder), ec))
      throw std::runtime_error(folder + " already has files. Give an empty folder, or add --overwrite");
  };
  auto notSaved = [&] {
    if (!was && out.empty() && !inPlace)
      std::cerr << "note: the model was not numbered; the marks used here are not saved (add --in-place to keep them)\n";
  };

  if (verb == "check") {
    const json r = call(box, "steel.check()")["result"];
    if (asJson) std::cout << r.dump() << "\n";
    else if (r.empty()) std::cout << "No problems\n";
    else
      for (const json& p : r) {
        std::cout << p.value("problem", "") << "  " << p.value("object", "");
        if (p.contains("notes"))
          for (const json& n : p["notes"]) std::cout << "  " << n.get<std::string>();
        std::cout << "\n";
      }
    return r.empty() ? 0 : 1;
  }
  if (verb == "number") {
    if (out.empty() && !inPlace) throw std::runtime_error("steel number changes the model: add -o <out> or --in-place");
    call(box, "steel.number()");
    save();
    return 0;
  }
  if (verb == "report") {
    if (words.size() < 3) throw std::runtime_error("steel report <file> <kind>: " + std::string(kUsage));
    if (!to.empty() && to != "csv" && to != "txt") throw std::runtime_error("--to is csv or txt");
    if (!was) call(box, "steel.number()");
    const steel::Table t = steel::report(h.doc(), words[2]);
    const bool csv = to == "csv" || (to.empty() && folder.ends_with(".csv"));
    const std::string text = csv ? t.csv() : t.text();
    if (folder.empty()) std::cout << text;
    else {
      std::error_code ec;
      if (!overwrite && fs::exists(path(folder), ec)) throw std::runtime_error(folder + " is there already. Add --overwrite to write over it");
      std::ofstream f(path(folder), std::ios::binary);
      f << text;
      if (!f.flush()) throw std::runtime_error("could not write " + folder);
      std::cerr << "wrote " << folder << "\n";
    }
    notSaved();
    return 0;
  }
  freshFolder();
  std::string code = "steel.number(); ";
  if (verb == "nc") code += "steel.exportNc(" + jsText(folder) + ")";
  else if (verb == "dxf") code += "steel.exportPlates(" + jsText(folder) + ")";
  else {
    std::string t, wanted;
    for (char c : types + ",")
      if (c != ',') t += char(std::toupper(static_cast<unsigned char>(c)));
      else if (!t.empty()) {
        if (t != "W" && t != "A" && t != "J" && t != "G") throw std::runtime_error("--types is a list of W, A, J, G");
        code += "steel.draw(" + jsText(t) + "); ";
        wanted += t;
        t.clear();
      }
    // Only the types asked for, also when the file holds other drawings.
    code += "steel.exportDrawings(" + jsText(folder) + ", {format: " + jsText(to.empty() ? "pdf" : to) + ", drawings: steel.drawings().filter(d => " +
            jsText(wanted) + ".includes(d.type)).map(d => d.number).join(',')})";
  }
  h.print = [](const std::string& s) { std::cout << s << std::endl; };
  const json r = call(box, code);
  if (asJson) std::cout << r.dump() << "\n";
  else if (r.contains("said")) std::cout << r["said"].get<std::string>() << "\n";
  notSaved();
  save();
  return 0;
}

}  // namespace ak::cli
