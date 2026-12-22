// Spelling check for the words of a drawing, against a plain list of words.
#pragma once

#include "db.hpp"

#include <functional>
#include <string>
#include <unordered_set>
#include <vector>

namespace ak::draft {

class Speller {
 public:
  void load(const std::string& list);                      // one word a line; names begin with a capital
  void learn(const std::string& word);                     // right from now on
  bool empty() const { return words_.empty(); }
  std::size_t size() const { return words_.size(); }
  bool knows(const std::string& word) const;
  std::vector<std::string> guesses(const std::string& word, std::size_t most = 8) const;   // likeliest first, in the same capitals
  std::unordered_set<std::string> learnt;                  // to be kept by the app
  std::function<std::string()> source;                     // where the list comes from, read when first needed
  static Speller& instance();                              // shared by every open drawing

 private:
  std::unordered_set<std::string> words_;                  // in small letters
  std::unordered_set<std::string> names_;                  // only right with a capital, kept in small letters
};

struct Misspelt { std::string word; std::size_t at = 0; };
std::vector<Misspelt> misspelt(const std::string& text, const Speller& s);

}  // namespace ak::draft
