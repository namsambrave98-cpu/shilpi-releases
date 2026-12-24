#include <akriti/draft/engine.hpp>
#include <akriti/draft/spell.hpp>
#include <akriti/draft/text.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <functional>

namespace ak::draft {

namespace {
bool letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
bool capital(char c) { return c >= 'A' && c <= 'Z'; }
bool shouted(const std::string& w) { return std::none_of(w.begin(), w.end(), [](char c) { return c >= 'a' && c <= 'z'; }); }

// Changes needed to turn one word into the other: a letter more, less or other, or two swapped. `most` + 1 when more.
int apart(const std::string& a, const std::string& b, int most) {
  const int n = int(a.size()), m = int(b.size());
  if (std::abs(n - m) > most) return most + 1;
  std::array<std::array<int, 40>, 3> d;
  if (m >= 39 || n >= 39) return most + 1;
  for (int j = 0; j <= m; ++j) d[0][std::size_t(j)] = j;
  for (int i = 1; i <= n; ++i) {
    auto &r = d[std::size_t(i % 3)], &p = d[std::size_t((i + 2) % 3)], &pp = d[std::size_t((i + 1) % 3)];
    r[0] = i;
    int low = i;
    for (int j = 1; j <= m; ++j) {
      const auto J = std::size_t(j);
      const char x = a[std::size_t(i - 1)], y = b[J - 1];
      int v = std::min({p[J] + 1, r[J - 1] + 1, p[J - 1] + (x != y)});
      if (i > 1 && j > 1 && x == b[J - 2] && a[std::size_t(i - 2)] == y) v = std::min(v, pp[J - 2] + 1);
      r[J] = v;
      low = std::min(low, v);
    }
    if (low > most) return most + 1;
  }
  return d[std::size_t(n % 3)][std::size_t(m)];
}
}  // namespace

Speller& Speller::instance() { static Speller s; return s; }

void Speller::load(const std::string& list) {
  for (std::size_t i = 0; i < list.size();) {
    std::size_t e = std::min(list.find('\n', i), list.size());
    std::string w = list.substr(i, e - i);
    while (!w.empty() && (w.back() == '\r' || w.back() == ' ')) w.pop_back();
    if (!w.empty()) (capital(w[0]) ? names_ : words_).insert(lower(w));
    i = e + 1;
  }
}
void Speller::learn(const std::string& w) { words_.insert(lower(w)); learnt.insert(lower(w)); }

bool Speller::knows(const std::string& word) const {
  std::string w = lower(word);
  auto have = [&](const std::string& q) { return words_.count(q) || (capital(word[0]) && names_.count(q)); };
  if (word.empty() || have(w)) return true;
  if (w.size() > 2 && w.ends_with("'s")) return have(w.substr(0, w.size() - 2));
  if (w.size() > 2 && w.ends_with("s'")) return have(w.substr(0, w.size() - 1));
  return false;
}
std::vector<std::string> Speller::guesses(const std::string& word, std::size_t most) const {
  const std::string w = lower(word);
  struct G { int cost; std::string s; };
  std::vector<G> g;
  const int far = w.size() < 5 ? 1 : 2;
  auto look = [&](const std::unordered_set<std::string>& in, bool name) {
    for (auto& q : in) {
      if (q.rfind("nazi", 0) == 0) continue;               // never offered
      const int k = apart(w, q, far);
      if (k > far) continue;
      std::string s = q;
      if (name) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
      // Nearest first; people get the first letter right, and mostly drop or double a letter.
      auto thin = [](const std::string& t) { std::string o; for (char c : t) if (o.empty() || (o.back() != c && std::string_view("aeiou").find(c) == std::string_view::npos)) o += c; return o; };
      g.push_back({k * 10 + (q[0] != w[0] ? 6 : 0) + (thin(q) != thin(w) ? 3 : 0) + (name ? 2 : 0) + (q.size() < w.size() ? 1 : 0), s});
    }
  };
  look(words_, false);
  look(names_, true);
  for (std::size_t i = 2; i + 2 <= w.size(); ++i) {        // two words run together
    const std::string a = w.substr(0, i), b = w.substr(i);
    if (words_.count(a) && words_.count(b)) g.push_back({12 + int(std::max(a.size(), b.size()) - std::min(a.size(), b.size())), a + " " + b});
  }
  std::sort(g.begin(), g.end(), [](auto& a, auto& b) { return a.cost != b.cost ? a.cost < b.cost : a.s < b.s; });
  std::vector<std::string> o;
  for (auto& q : g) {
    std::string s = q.s;
    if (word.size() > 1 && shouted(word)) for (char& c : s) c = char(std::toupper(static_cast<unsigned char>(c)));
    else if (capital(word[0])) s[0] = char(std::toupper(static_cast<unsigned char>(s[0])));
    if (std::find(o.begin(), o.end(), s) == o.end()) o.push_back(s);
    if (o.size() == most) break;
  }
  return o;
}

std::vector<Misspelt> misspelt(const std::string& t, const Speller& s) {
  std::vector<Misspelt> out;
  // Runs without spaces first: part numbers, file names, sizes and other alphabets are not words.
  for (std::size_t i = 0; i < t.size();) {
    while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
    std::size_t e = i;
    while (e < t.size() && !std::isspace(static_cast<unsigned char>(t[e]))) ++e;
    const std::string run = t.substr(i, e - i);
    bool skip = run.find("%<") != std::string::npos || run.find("%%") != std::string::npos;
    for (std::size_t k = 0; k < run.size(); ++k) {
      const auto c = static_cast<unsigned char>(run[k]);
      skip |= std::isdigit(c) || c == '_' || c == '@' || c == '\\' || (c == '.' && k > 0 && k + 1 < run.size() && letter(run[k - 1]) && letter(run[k + 1]));
      // Letters of other alphabets; signs such as x, a degree or a long dash are fine.
      skip |= c >= 0xC4 && c != 0xE2;
    }
    if (!skip) for (std::size_t a = 0; a < run.size();) {
      if (!letter(run[a])) { ++a; continue; }
      std::size_t b = a;
      while (b < run.size() && (letter(run[b]) || (run[b] == '\'' && b + 1 < run.size() && letter(run[b + 1])))) ++b;
      const std::string w = run.substr(a, b - a);
      const bool code = w.size() < 3 || (w.size() < 5 && shouted(w)) || (!shouted(w) && std::any_of(w.begin() + 1, w.end(), capital));
      if (!code && !s.knows(w)) out.push_back({w, i + a});
      a = b;
    }
    i = e;
  }
  return out;
}

namespace {
// The same change in the text with formatting codes, when the word stands there as it is.
void change(Entity& e, std::string& text, std::size_t at, const std::string& was, const std::string& now) {
  const std::string old = text;
  text.replace(at, was.size(), now);
  if (e.raw.empty() || &text != &e.text) return;
  std::size_t nth = 0, k = 0;
  for (std::size_t p = 0; (p = old.find(was, p)) != std::string::npos && p < at; ++p) ++nth;
  for (std::size_t p = 0; (p = e.raw.find(was, p)) != std::string::npos; ++p, ++k)
    if (k == nth) {
      std::string raw = e.raw;
      raw.replace(p, was.size(), now);
      if (plainText(raw, e.type != EType::Text) == text) { e.raw = raw; return; }
      break;
    }
  e.raw.clear();
}

Task<> cmdSpell(Session& s) {
  Speller& book = Speller::instance();
  if (book.empty() && book.source) book.load(book.source());
  if (book.empty()) throw Fail("The list of words was not found (share/" AK_APP_SLUG "/words/english.txt).");
  auto ids = co_await s.select("Select objects, or Enter for all");
  if (ids.empty()) ids = s.db.order();
  std::unordered_set<std::string> skip;
  std::map<std::string, std::string> always;
  int changed = 0;
  std::size_t texts = 0;
  for (Id id : ids) {
    const Entity* o = s.db.get(id);
    if (!o || (!o->field.empty())) continue;
    const std::size_t parts = o->type == EType::Insert ? o->attribs.size() : o->type == EType::Text || o->type == EType::MText || o->type == EType::Leader || o->type == EType::Dimension ? 1 : 0;
    for (std::size_t part = 0; part < parts; ++part) {
      std::size_t from = 0;
      ++texts;
      for (;;) {
        Entity e = *s.db.get(id);
        if (e.type == EType::Insert && !e.attribs[part].field.empty()) break;
        std::string& text = e.type == EType::Insert ? e.attribs[part].value : e.text;
        std::optional<Misspelt> hit;
        for (auto& m : misspelt(text, book)) if (m.at >= from && !skip.count(m.word)) { hit = m; break; }
        if (!hit) break;
        std::string to;
        if (auto a = always.find(hit->word); a != always.end()) to = a->second;
        else {
          const auto g = book.guesses(hit->word);
          std::string all;
          for (auto& w : g) all += (all.empty() ? "" : "\n") + w;
          s.str["spellword"] = hit->word;
          s.str["spellguess"] = all;
          s.str["spelltext"] = text;
          s.num["spellat"] = double(hit->at);
          const Box2 b = s.db.box(id);
          s.ui({"lookat", "", {b.lo, b.hi}});
          s.selection = {id};
          std::string shown;
          for (auto& w : g) shown += (shown.empty() ? "" : ", ") + w;
          s.print("Not in the dictionary: " + hit->word + (shown.empty() ? "" : "   Perhaps: " + shown));
          std::vector<std::string> keys{"Ignore", "ignore All", "aDd", "Change all", "eXit"};
          Reply r = co_await s.askText("Enter spelling", g.empty() ? hit->word : g[0], keys);
          s.selection.clear();
          if (r.key("eXit")) { s.print("Spelling check stopped. " + std::to_string(changed) + " word(s) changed."); co_return; }
          if (r.key("Ignore")) { from = hit->at + hit->word.size(); continue; }
          if (r.key("ignore All")) { skip.insert(hit->word); continue; }
          if (r.key("aDd")) { book.learn(hit->word); s.ui({"learnt", hit->word, {}}); continue; }
          if (r.key("Change all")) {
            Reply q = co_await s.askText("Change them all to", g.empty() ? hit->word : g[0]);
            to = q.kind == Reply::Text ? q.s : g.empty() ? hit->word : g[0];
            always[hit->word] = to;
          } else to = r.kind == Reply::Text ? r.s : g.empty() ? hit->word : g[0];
        }
        from = hit->at + to.size();
        if (to == hit->word) continue;
        change(e, text, hit->at, hit->word, to);
        s.db.set(id, e);
        ++changed;
      }
    }
  }
  s.print("Spelling check complete: " + std::to_string(texts) + " text(s) read, " + std::to_string(changed) + " word(s) changed.");
}
}  // namespace
void registerSpell(Commands& c) { c.add({"SPELL", {"SP"}, "Annotate", "Check the spelling of texts", cmdSpell}); }

}  // namespace ak::draft
