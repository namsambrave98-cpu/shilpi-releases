// Annotation styles on the drafting screen, and the settings of selected dimensions: the rows of the 3D side.
#include "ui.hpp"

#include "../annotation_rows.hpp"

#include <akriti/draft/dims.hpp>
#include <akriti/draft/note.hpp>

#include <algorithm>

namespace ak::app {

using draft::dimSettings;
using draft::DimStyleDef;
using draft::dimStyleFrom;
using draft::Entity;
using draft::EType;
using draft::Id;
using draft::noteOf;
using draft::sameName;
using draft::setDimSetting;
using draft::setOwn;
using draft::Settings;
using draft::Tables;

void DraftUi::dimensionRows(const Entity& first, const std::function<void(const std::string&, const std::function<void(Entity&)>&)>& each) {
  auto& db = d().db;
  // The same rows as in the model: what this one has of its own stands out, x takes it back to the style.
  static std::map<std::string, std::string> typing;
  const Annotation a = noteOf(first, db.tables());
  if (ImGui::Button("Edit styles")) dimstyle_ = true;
  if (std::any_of(first.own.begin(), first.own.end(), [](auto& k) { return k.first != "MeasureScale"; })) {
    ImGui::SameLine();
    if (ImGui::Button("Back to style")) each("Back to style", [](Entity& e) { std::erase_if(e.own.held(), [](auto& k) { return k.first != "MeasureScale"; }); e.block.clear(); });
  }
  notes::settingRows(a.kind, typing, [&](const std::string& k) { return annotation::value(a, k); }, [&](const std::string& k) { return first.own.count(k) > 0; },
                          [&](const annotation::StyleField& f, const std::string& v) {
                            try { annotation::checked(f, v); } catch (const std::exception& e) { print(e.what()); return; }
                            each(f.label, [&](Entity& e) { if (e.type == EType::Leader && f.key == "TextHeight") e.height = 0; setOwn(e, db.tables(), f.key, v); });
                          },
                          [&](const annotation::StyleField& f) { each(f.label, [&](Entity& e) { e.own.erase(f.key); e.block.clear(); }); });
}

// The list the 3D side has: a drawing and its model share their styles.
void DraftUi::dimStyleWindow() {
  if (!dimstyle_) return;
  if (beginWindow("Annotation styles", &dimstyle_, {700, 620}, ui_)) {
    static notes::StyleState state;
    notes::StyleBook book;
    auto tables = [&]() -> const Tables& { return d().db.tables(); };
    book.list = [&] {
      std::vector<AnnotationStyle> all;
      for (auto& k : tables().dimStyles) if (k.name.find('|') == std::string::npos) all.push_back({k.name, dimSettings(k, tables())});
      return all;
    };
    book.current = [&] { return tables().dimStyle; };
    book.use = [&](const std::string& n) { changeTables("Annotation style", [&](Tables& t) { t.dimStyle = n; }); };
    book.put = [&](const AnnotationStyle& s) {
      Tables t = tables();
      auto k = std::find_if(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& q) { return sameName(q.name, s.name); });
      if (k == t.dimStyles.end()) t.dimStyles.push_back(dimStyleFrom(t, s.name, s.set));
      else {
        DimStyleDef q = *k;
        const Settings now = dimSettings(q, t);
        for (auto& f : annotation::styleFields()) {
          auto a = now.find(f.key);
          auto b = s.set.find(f.key);
          const std::string want = b == s.set.end() ? f.standard : b->second;
          if ((a == now.end() ? f.standard : a->second) != want) setDimSetting(t, q, f.key, want);
        }
        for (auto& w : t.dimStyles) if (sameName(w.name, s.name)) w = q;
      }
      changeTables("Annotation style", [&](Tables& w) { w = t; });
    };
    book.rename = [&](const std::string& a, const std::string& b) {
      if (b.empty()) throw std::runtime_error("the style needs a name");
      for (auto& k : tables().dimStyles) if (!sameName(k.name, a) && sameName(k.name, b)) throw std::runtime_error("there is a style called " + b + " already");
      Tables t = tables();
      for (auto& k : t.dimStyles) if (k.name == a) k.name = b;
      if (t.dimStyle == a) t.dimStyle = b;
      if (t.leaderStyle == a) t.leaderStyle = b;
      restyle(a, b, t);
    };
    book.remove = [&](const std::string& n) {
      Tables t = tables();
      if (t.dimStyles.size() < 2) throw std::runtime_error("one style has to stay");
      std::erase_if(t.dimStyles, [&](auto& k) { return k.name == n; });
      std::string to = "Default";
      if (std::none_of(t.dimStyles.begin(), t.dimStyles.end(), [&](auto& k) { return k.name == to; })) to = t.dimStyles[0].name;
      if (t.dimStyle == n) t.dimStyle = to;
      if (t.leaderStyle == n) t.leaderStyle.clear();
      restyle(n, to, t);
    };
    book.say = [&](const std::string& s) { print(s); };
    notes::styleBody(book, state, ui_);
  }
  ImGui::End();
}
// Everything drawn in one style takes another, blocks and sheets included.
void DraftUi::restyle(const std::string& from, const std::string& to, Tables t) {
  auto uses = [&](const Entity& e) { return (e.type == EType::Dimension || e.type == EType::Leader) && sameName(e.style, from); };
  edit("Annotation style", [&] {
    for (auto& [n, b] : t.blocks)
      if (std::any_of(b->entities.begin(), b->entities.end(), uses)) {
        auto q = std::make_shared<draft::BlockDef>(*b);
        for (auto& e : q->entities) if (uses(e)) e.style = to;
        b = q;
      }
    auto& db = d().db;
    db.setTables(t);
    std::vector<Id> ids = db.orderOf("");
    for (auto& l : t.layouts) { const auto more = db.orderOf(l.name); ids.insert(ids.end(), more.begin(), more.end()); }
    for (Id i : ids) if (uses(*db.get(i))) { Entity e = *db.get(i); e.style = to; db.set(i, e); }
  });
}

}  // namespace ak::app
