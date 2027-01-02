// Pages of PDF files: attached to draw over, or turned into objects.
#include <akriti/draft/display.hpp>
#include <akriti/draft/engine.hpp>
#include <akriti/draft/geom2d.hpp>
#include <akriti/draft/pdf.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <filesystem>

namespace ak::draft {

std::optional<std::pair<std::string, int>> pdfPage(const std::string& path) {
  std::string f = path;
  int page = 1;
  if (const auto at = path.find_last_of('|'); at != std::string::npos) {
    f = path.substr(0, at);
    page = std::max(1, std::atoi(path.c_str() + at + 1));
  }
  if (f.size() < 5 || !sameName(f.substr(f.size() - 4), ".pdf")) return std::nullopt;
  return std::pair{f, page};
}
std::string pdfPath(const std::string& file, int page) { return page > 1 ? file + "|" + std::to_string(page) : file; }

double unitsPerInch(const Tables& t) {
  const std::string u = lower(t.insunits);
  if (u == "inches") return 1;
  if (u == "feet") return 1 / 12.;
  if (u == "centimeters") return 2.54;
  if (u == "meters") return 0.0254;
  if (u == "millimeters") return 25.4;
  return t.metric ? 25.4 : 1;
}

void settlePdf(MemDb& page) {
  for (Id i : std::vector<Id>(page.orderOf(""))) {
    Entity e = *page.get(i);
    if (e.type == EType::Text && e.boxWidth > 0) {
      const double want = e.boxWidth;
      e.boxWidth = 0;
      const auto l = layoutText(e, page.tables());
      const double have = l.box.hi.x - l.box.lo.x;
      if (have > 0) e.widthFactor = std::clamp(want / have, 0.4, 2.5);
      page.set(i, e);
    } else if (e.type == EType::Image) {
      std::error_code ec;
      const std::string m = e.text + ".mask.png";
      const std::filesystem::path mask(std::u8string(m.begin(), m.end()));
      if (!std::filesystem::exists(mask, ec)) continue;
      const std::string to = e.text.substr(0, e.text.find_last_of('.')) + ".png";
      if (auto b = loadBitmap(e.text); b && savePng(*b, to)) {
        std::filesystem::remove(mask, ec);
        std::filesystem::remove(std::filesystem::path(std::u8string(e.text.begin(), e.text.end())), ec);
        e.text = to;
        page.set(i, e);
      }
    }
  }
}

namespace {
using Ents = std::vector<Entity>;

// Puts something down that was measured in inches of paper: where, how large, which way. `ref`: two points on it and the distance they really have.
struct Put { P2 at; double scale = 1, turn = 0; };
Task<std::optional<Put>> place(Session& s, std::function<void(const Put&, Ents&)> show) {
  const double usual = unitsPerInch(s.tables()), base = s.tables().ucs.angle;
  Put q;
  q.scale = usual;
  q.turn = base;
  Reply p = co_await s.askPoint("Specify insertion point", {}, {}, [show, q](P2 c, Ents& out) { Put k = q; k.at = c; show(k, out); });
  if (p.kind != Reply::Point) co_return std::nullopt;
  q.at = p.p;
  Preview still = [show, q](P2, Ents& out) { show(q, out); };
  std::vector<std::string> ref{"Reference"};
  Reply k = co_await s.askDistance("Specify scale factor", ref, q.at, formatLength(usual, 2, 6), still);
  if (k.key("Reference")) {
    Reply a = co_await s.askPoint("Pick two points with a known distance: first point", {}, {}, still);
    if (a.kind != Reply::Point) co_return std::nullopt;
    Reply b = co_await s.askPoint("Second point", {}, a.p, still);
    if (b.kind != Reply::Point || dist(a.p, b.p) < 1e-9) co_return std::nullopt;
    const double now = dist(a.p, b.p);
    k = co_await s.askDistance("Enter the real distance between them", {}, {}, s.len(now), still);
    if (k.kind == Reply::Number && k.n > 0) q.scale *= k.n / now;
  } else if (k.kind == Reply::Number && k.n > 0) q.scale = k.n;
  k = co_await s.askAngle("Specify rotation angle", {}, q.at, "0", [show, q](P2 c, Ents& out) { Put w = q; w.turn = (c - q.at).angle(); show(w, out); });
  q.turn = s.direction(k, 0);
  co_return q;
}
Xform move(const Put& q) { return Xform::move(q.at) * Xform::rotate({}, q.turn) * Xform::scale({}, q.scale, q.scale); }

Task<> cmdAttach(Session& s) {
  const std::string name = std::exchange(s.str["pdfname"], "");
  if (name.empty()) { s.ui({"pdfattach", "", {}}); co_return; }
  Entity e;
  e.type = EType::Insert;
  e.block = name;
  auto with = [e](const Put& q) { Entity k = e; k.v = {{q.at}}; k.sx = k.sy = q.scale; k.rotation = q.turn; return k; };
  auto q = co_await place(s, [with](const Put& k, Ents& out) { out.push_back(with(k)); });
  if (q) s.add(with(*q));
}

Task<> cmdImport(Session& s) {
  std::vector<std::string> keys{"File"};
  bool any = false;   // with none attached there is nothing to pick: straight to the file
  for (auto& [n, b] : s.tables().blocks) any |= pdfPage(b->path).has_value();
  while (any) {
    Reply r = co_await s.askEntity("Select an attached PDF", keys, false, "File");
    if (r.kind != Reply::Pick) break;
    const Entity e = *s.db.get(r.id);
    auto* b = e.type == EType::Insert ? s.tables().block(e.block) : nullptr;
    if (!b || !pdfPage(b->path)) { s.print("That is not an attached PDF."); continue; }
    std::vector<std::string> keep{"Keep", "Detach"};
    Reply k = co_await s.askKey("The attached PDF itself", keep, "Detach");
    s.ui({"pdfobjects", (k.key("Keep") ? "keep " : "drop ") + std::to_string(r.id), {}});
    co_return;
  }
  s.ui({"pdfimport", "", {}});
}
// The window has read the page and put it aside.
Task<> cmdImportLine(Session& s) {
  auto page = std::exchange(s.brought, nullptr);
  if (!page || page->entities.empty()) { s.ui({"pdfimport", "", {}}); co_return; }
  // Large pages are shown by their edge while they are placed.
  Ents light;
  if (page->entities.size() <= 1500) light = page->entities;
  else {
    Box2 b;
    for (auto& e : page->entities) b.add(boundsIn(e, page->tables));
    light.push_back(makePolyline({b.lo, {b.hi.x, b.lo.y}, b.hi, {b.lo.x, b.hi.y}}, true));
    for (std::size_t i = 0; i < page->entities.size(); i += page->entities.size() / 700 + 1) light.push_back(page->entities[i]);
  }
  auto q = co_await place(s, [light](const Put& k, Ents& out) { const Xform m = move(k); for (auto e : light) transform(e, m), out.push_back(e); });
  if (!q) co_return;
  putPage(s.db, *page, move(*q), q->scale);
  s.print(std::to_string(page->entities.size()) + " objects made from the PDF.");
}
}  // namespace

void putPage(Db& db, const Clipboard& page, const Xform& m, double scale) {
  Tables t = db.tables();
  adoptTables(t, page.tables, page.entities);
  db.setTables(t);
  for (auto e : page.entities) {
    transform(e, m);
    e.handle.clear();
    if (!sameName(e.props.linetype, "ByLayer")) e.props.ltscale *= scale / std::max(1e-12, t.ltscale);   // dashes as long as they are drawn
    db.add(std::move(e));
  }
}

void registerPdf(Commands& c) {
  auto add = [&](const char* n, std::vector<std::string> a, const char* h, CommandFn f, bool edits = true) { c.add({n, std::move(a), "Reference", h, std::move(f), edits, false}); };
  add("PDFATTACH", {}, "Attach a page of a PDF to draw over", cmdAttach);
  add("PDFIMPORT", {}, "Turn a page of a PDF into lines and texts", cmdImport);
  add("-PDFIMPORT", {}, "Place a page that was read", cmdImportLine);
}

}  // namespace ak::draft
