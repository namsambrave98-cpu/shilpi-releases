// A list or a few words that most objects of a drawing don't have. They read and write like std::vector
// and std::string, but take the room of one pointer while empty, so a million lines stay small.
// Reading through a const one makes nothing; asking to change one makes its contents.
#pragma once

#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace ak::draft {

template <class Held>
class Sparse {
 public:
  Sparse() = default;
  Sparse(const Held& v) : p_(v.empty() ? nullptr : std::make_unique<Held>(v)) {}
  Sparse(Held&& v) : p_(v.empty() ? nullptr : std::make_unique<Held>(std::move(v))) {}
  Sparse(const Sparse& o) : p_(o.empty() ? nullptr : std::make_unique<Held>(*o.p_)) {}
  // Moving compacts too: what was asked for but stayed empty is dropped.
  Sparse(Sparse&& o) noexcept {
    if (!o.empty()) p_ = std::move(o.p_);
  }
  // Once made, the contents stay where they are until this goes: a reference to them stays good, as it
  // would with a plain string or list. Copying and moving the whole object drops what is empty.
  Sparse& operator=(const Sparse& o) {
    if (this == &o) return *this;
    if (o.empty()) clear();
    else held() = *o.p_;
    return *this;
  }
  Sparse& operator=(Sparse&& o) noexcept {
    if (this == &o) return *this;
    if (o.empty()) clear();
    else if (p_) *p_ = std::move(*o.p_);
    else p_ = std::move(o.p_);
    return *this;
  }
  Sparse& operator=(const Held& v) {
    if (v.empty()) clear();
    else held() = v;
    return *this;
  }
  Sparse& operator=(Held&& v) {
    if (v.empty()) clear();
    else if (p_) *p_ = std::move(v);
    else p_ = std::make_unique<Held>(std::move(v));
    return *this;
  }

  const Held& get() const {
    static const Held none;
    return p_ ? *p_ : none;
  }
  Held& held() {
    if (!p_) p_ = std::make_unique<Held>();
    return *p_;
  }
  operator const Held&() const { return get(); }
  operator Held&() & { return held(); }

  bool empty() const { return !p_ || p_->empty(); }
  std::size_t size() const { return p_ ? p_->size() : 0; }
  void clear() {
    if (p_) p_->clear();
  }
  auto begin() const { return get().begin(); }
  auto end() const { return get().end(); }
  auto begin() { return held().begin(); }
  auto end() { return held().end(); }
  void swap(Held& v) { held().swap(v); }

  friend bool operator==(const Sparse& a, const Sparse& b) { return a.get() == b.get(); }
  friend bool operator==(const Sparse& a, const Held& b) { return a.get() == b; }

 protected:
  std::unique_ptr<Held> p_;
};

template <class T>
class SparseList : public Sparse<std::vector<T>> {
  using Base = Sparse<std::vector<T>>;

 public:
  using Base::Base;
  using Base::operator=;
  using value_type = T;
  SparseList() = default;
  SparseList(std::initializer_list<T> v) : Base(std::vector<T>(v)) {}
  SparseList& operator=(std::initializer_list<T> v) {
    Base::operator=(std::vector<T>(v));
    return *this;
  }
  const T& operator[](std::size_t i) const { return this->get()[i]; }
  T& operator[](std::size_t i) { return this->held()[i]; }
  const T& at(std::size_t i) const { return this->get().at(i); }
  T& at(std::size_t i) { return this->held().at(i); }
  void pop_back() { this->held().pop_back(); }
  void push_back(const T& v) { this->held().push_back(v); }
  void push_back(T&& v) { this->held().push_back(std::move(v)); }
  template <class... A>
  T& emplace_back(A&&... a) {
    return this->held().emplace_back(std::forward<A>(a)...);
  }
  void resize(std::size_t n) {
    if (n) this->held().resize(n);
    else this->clear();
  }
  void reserve(std::size_t n) {
    if (n) this->held().reserve(n);
  }
  template <class... A>
  void assign(A&&... a) {
    this->held().assign(std::forward<A>(a)...);
  }
  template <class... A>
  auto insert(A&&... a) {
    return this->held().insert(std::forward<A>(a)...);
  }
  template <class... A>
  auto erase(A&&... a) {
    return this->held().erase(std::forward<A>(a)...);
  }
  const T& front() const { return this->get().front(); }
  const T& back() const { return this->get().back(); }
  T& front() { return this->held().front(); }
  T& back() { return this->held().back(); }
  const T* data() const { return this->get().data(); }
};

class SparseText : public Sparse<std::string> {
  using Base = Sparse<std::string>;

 public:
  using Base::operator=;
  SparseText() = default;
  // Explicit, so that choosing between one of these and a std::string gives a std::string.
  explicit SparseText(const std::string& v) : Base(v) {}
  explicit SparseText(std::string&& v) : Base(std::move(v)) {}
  SparseText(const char* v) : Base(std::string(v)) {}
  SparseText& operator=(const char* v) {
    Base::operator=(std::string(v ? v : ""));         // `text = {}` comes here with nothing
    return *this;
  }
  const std::string& str() const { return get(); }
  const char* c_str() const { return get().c_str(); }
  SparseText& operator+=(const std::string& v) {
    held() += v;
    return *this;
  }
  SparseText& operator+=(char c) {
    held() += c;
    return *this;
  }
  template <class... A>
  auto find(A&&... a) const {
    return get().find(std::forward<A>(a)...);
  }
  template <class... A>
  auto rfind(A&&... a) const {
    return get().rfind(std::forward<A>(a)...);
  }
  template <class... A>
  auto find_first_of(A&&... a) const {
    return get().find_first_of(std::forward<A>(a)...);
  }
  template <class... A>
  auto find_last_of(A&&... a) const {
    return get().find_last_of(std::forward<A>(a)...);
  }
  template <class... A>
  auto compare(A&&... a) const {
    return get().compare(std::forward<A>(a)...);
  }
  std::string substr(std::size_t at = 0, std::size_t n = std::string::npos) const { return get().substr(at, n); }
  bool starts_with(std::string_view v) const { return get().starts_with(v); }
  char operator[](std::size_t i) const { return get()[i]; }
  char front() const { return get().front(); }
  char back() const { return get().back(); }

  friend bool operator==(const SparseText& a, const char* b) { return a.get() == b; }
  friend std::string operator+(const std::string& a, const SparseText& b) { return a + b.get(); }
  friend std::string operator+(const SparseText& a, const std::string& b) { return a.get() + b; }
  friend std::string operator+(const char* a, const SparseText& b) { return a + b.get(); }
  friend std::string operator+(const SparseText& a, const char* b) { return a.get() + b; }
};

template <class K, class V>
class SparseMap : public Sparse<std::map<K, V>> {
  using Base = Sparse<std::map<K, V>>;

 public:
  using Base::Base;
  using Base::operator=;
  SparseMap() = default;
  V& operator[](const K& k) { return this->held()[k]; }
  V& operator[](K&& k) { return this->held()[std::move(k)]; }
  const V& at(const K& k) const { return this->get().at(k); }
  V& at(const K& k) { return this->held().at(k); }
  std::size_t count(const K& k) const { return this->get().count(k); }
  bool contains(const K& k) const { return this->get().count(k) != 0; }
  auto find(const K& k) const { return this->get().find(k); }
  auto find(const K& k) { return this->held().find(k); }
  std::size_t erase(const K& k) { return this->p_ ? this->p_->erase(k) : 0; }
  template <class It>
  auto erase(It it) { return this->held().erase(it); }
  template <class... A>
  auto insert(A&&... a) { return this->held().insert(std::forward<A>(a)...); }
  template <class... A>
  auto emplace(A&&... a) { return this->held().emplace(std::forward<A>(a)...); }
  template <class... A>
  auto try_emplace(A&&... a) { return this->held().try_emplace(std::forward<A>(a)...); }
};

}  // namespace ak::draft
