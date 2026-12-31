// A part most objects don't have. It reads like std::optional and copies like one, but takes the room
// of one pointer while it is empty, so that a record with many such parts stays small in a large file.
#pragma once

#include <memory>
#include <optional>
#include <utility>

namespace ak {

template <class T>
class Maybe {
 public:
  Maybe() = default;
  Maybe(std::nullopt_t) {}
  Maybe(const T& v) : p_(std::make_unique<T>(v)) {}
  Maybe(T&& v) : p_(std::make_unique<T>(std::move(v))) {}
  Maybe(const std::optional<T>& v) : p_(v ? std::make_unique<T>(*v) : nullptr) {}
  Maybe(std::optional<T>&& v) : p_(v ? std::make_unique<T>(std::move(*v)) : nullptr) {}
  Maybe(const Maybe& o) : p_(o.p_ ? std::make_unique<T>(*o.p_) : nullptr) {}
  Maybe(Maybe&&) noexcept = default;
  Maybe& operator=(Maybe&&) noexcept = default;
  Maybe& operator=(const Maybe& o) {
    if (this != &o) p_ = o.p_ ? std::make_unique<T>(*o.p_) : nullptr;
    return *this;
  }
  Maybe& operator=(std::nullopt_t) {
    p_.reset();
    return *this;
  }
  Maybe& operator=(const T& v) {
    if (p_) *p_ = v;
    else p_ = std::make_unique<T>(v);
    return *this;
  }
  Maybe& operator=(T&& v) {
    if (p_) *p_ = std::move(v);
    else p_ = std::make_unique<T>(std::move(v));
    return *this;
  }

  explicit operator bool() const { return bool(p_); }
  bool has_value() const { return bool(p_); }
  T* operator->() { return p_.get(); }
  const T* operator->() const { return p_.get(); }
  T& operator*() { return *p_; }
  const T& operator*() const { return *p_; }
  T& value() {
    if (!p_) throw std::bad_optional_access();
    return *p_;
  }
  const T& value() const {
    if (!p_) throw std::bad_optional_access();
    return *p_;
  }
  T value_or(T other) const { return p_ ? *p_ : std::move(other); }
  template <class... A>
  T& emplace(A&&... a) {
    p_ = std::make_unique<T>(std::forward<A>(a)...);
    return *p_;
  }
  void reset() { p_.reset(); }
  // A copy as std::optional, for code that keeps or passes one on.
  std::optional<T> get() const { return p_ ? std::optional<T>(*p_) : std::nullopt; }

  friend bool operator==(const Maybe& a, const Maybe& b) { return a.p_ && b.p_ ? *a.p_ == *b.p_ : !a.p_ && !b.p_; }
  friend bool operator==(const Maybe& a, std::nullopt_t) { return !a.p_; }

 private:
  std::unique_ptr<T> p_;
};

}  // namespace ak
