// The objects of a document by their numbers, in order. Used like a std::map, but a copy costs next
// to nothing however many objects there are: every undo step holds one. What two copies have in
// common stays shared, in pieces of up to 128 objects; a change copies only the piece it is in.
#pragma once

#include <cstddef>
#include <iterator>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ak {

template <class Id, class Ptr>
class PieceMap {
 public:
  using value_type = std::pair<Id, Ptr>;
  using Piece = std::vector<value_type>;                 // never empty, in order
  using Pieces = std::vector<std::shared_ptr<Piece>>;

  // Walks over the map as it was when the walk began, whatever is changed meanwhile.
  class const_iterator {
   public:
    using iterator_category = std::bidirectional_iterator_tag;
    using value_type = PieceMap::value_type;
    using difference_type = std::ptrdiff_t;
    using pointer = const value_type*;
    using reference = const value_type&;
    const_iterator() = default;
    reference operator*() const { return (*piece())[i_]; }
    pointer operator->() const { return &**this; }
    const_iterator& operator++() {
      if (++i_ == piece()->size()) ++p_, i_ = 0;
      return *this;
    }
    const_iterator operator++(int) { auto was = *this; return ++*this, was; }
    const_iterator& operator--() {
      if (i_ == 0) --p_, i_ = piece()->size();
      --i_;
      return *this;
    }
    const_iterator operator--(int) { auto was = *this; return --*this, was; }
    // The end of one walk is the end of any other, so that a map may change while it is walked over.
    bool operator==(const const_iterator& o) const {
      const bool e = atEnd(), f = o.atEnd();
      return e || f ? e == f : p_ == o.p_ && i_ == o.i_;
    }

   private:
    friend class PieceMap;
    const_iterator(std::shared_ptr<const Pieces> all, std::size_t p, std::size_t i) : all_(std::move(all)), p_(p), i_(i) {}
    bool atEnd() const { return !all_ || p_ >= all_->size(); }
    const std::shared_ptr<Piece>& piece() const { return (*all_)[p_]; }
    std::shared_ptr<const Pieces> all_;
    std::size_t p_ = 0, i_ = 0;
  };
  using iterator = const_iterator;
  using const_reverse_iterator = std::reverse_iterator<const_iterator>;

  PieceMap() = default;
  PieceMap(const PieceMap&) = default;
  PieceMap& operator=(const PieceMap&) = default;
  PieceMap(PieceMap&& o) noexcept : all_(std::move(o.all_)), size_(std::exchange(o.size_, 0)) { o.all_ = nullptr; }
  PieceMap& operator=(PieceMap&& o) noexcept {
    all_ = std::move(o.all_), size_ = std::exchange(o.size_, 0);
    return *this;
  }

  std::size_t size() const { return size_; }
  bool empty() const { return size_ == 0; }
  bool sameAs(const PieceMap& o) const { return all_ == o.all_; }  // a copy that nothing was changed in since
  const_iterator begin() const { return {all_, 0, 0}; }
  const_iterator end() const { return {all_, all_ ? all_->size() : 0, 0}; }

  const Ptr* get(Id id) const {  // the quick way: null when it is not there
    const auto [p, i] = place(id);
    return hit(p, i, id) ? &(*(*all_)[p])[i].second : nullptr;
  }
  const_iterator find(Id id) const {
    const auto [p, i] = place(id);
    return hit(p, i, id) ? const_iterator{all_, p, i} : end();
  }
  std::size_t count(Id id) const { return get(id) ? 1 : 0; }
  bool contains(Id id) const { return get(id) != nullptr; }
  const Ptr& at(Id id) const {
    if (auto* p = get(id)) return *p;
    throw std::out_of_range("no such object");
  }

  void set(Id id, Ptr v) {
    auto [p, i] = place(id);
    if (hit(p, i, id)) {
      own(p)[i].second = std::move(v);
      return;
    }
    ++size_;
    if (!all_ || all_->empty()) {
      list().push_back(std::make_shared<Piece>(Piece{{id, std::move(v)}}));
      return;
    }
    if (p == all_->size()) --p, i = (*all_)[p]->size();  // after everything there is
    if ((*all_)[p]->size() >= kMost) {
      auto& pieces = list();
      const bool last = p + 1 == pieces.size() && i == pieces[p]->size();
      const Piece& full = *pieces[p];
      // Objects mostly come one after the other: then the full piece stays as it is, and shared.
      const std::size_t half = last ? kMost : kMost / 2;
      auto after = std::make_shared<Piece>(full.begin() + std::ptrdiff_t(half), full.end());
      if (!last) pieces[p] = std::make_shared<Piece>(full.begin(), full.begin() + std::ptrdiff_t(half));
      if (i >= half) i -= half, ++p, pieces.insert(pieces.begin() + std::ptrdiff_t(p), std::move(after));
      else pieces.insert(pieces.begin() + std::ptrdiff_t(p) + 1, std::move(after));
    }
    auto& piece = own(p);
    piece.insert(piece.begin() + std::ptrdiff_t(i), {id, std::move(v)});
  }
  std::size_t erase(Id id) {
    const auto [p, i] = place(id);
    if (!hit(p, i, id)) return 0;
    --size_;
    if ((*all_)[p]->size() == 1) {
      auto& pieces = list();
      pieces.erase(pieces.begin() + std::ptrdiff_t(p));
      return 1;
    }
    auto& piece = own(p);
    piece.erase(piece.begin() + std::ptrdiff_t(i));
    return 1;
  }
  void clear() { all_ = nullptr, size_ = 0; }

  // Calls f(id, value here or null, value there or null) for all that differ, quickly when most is shared.
  template <class F>
  void differences(const PieceMap& o, F&& f) const {
    std::size_t p = 0, i = 0, q = 0, j = 0;
    const std::size_t P = all_ ? all_->size() : 0, Q = o.all_ ? o.all_->size() : 0;
    while (p < P || q < Q) {
      if (p < P && q < Q && i == 0 && j == 0 && (*all_)[p] == (*o.all_)[q]) {
        ++p, ++q;
        continue;
      }
      const value_type* a = p < P ? &(*(*all_)[p])[i] : nullptr;
      const value_type* b = q < Q ? &(*(*o.all_)[q])[j] : nullptr;
      const bool stepA = a && (!b || !(b->first < a->first)), stepB = b && (!a || !(a->first < b->first));
      if (stepA && stepB) {
        if (a->second != b->second) f(a->first, &a->second, &b->second);
      } else if (stepA) {
        f(a->first, &a->second, static_cast<const Ptr*>(nullptr));
      } else {
        f(b->first, static_cast<const Ptr*>(nullptr), &b->second);
      }
      if (stepA && ++i == (*all_)[p]->size()) ++p, i = 0;
      if (stepB && ++j == (*o.all_)[q]->size()) ++q, j = 0;
    }
  }

 private:
  static constexpr std::size_t kMost = 128;
  bool hit(std::size_t p, std::size_t i, Id id) const { return all_ && p < all_->size() && i < (*all_)[p]->size() && (*(*all_)[p])[i].first == id; }
  // Where an id is or belongs: in the first piece that ends with it or later.
  std::pair<std::size_t, std::size_t> place(Id id) const {
    if (!all_) return {0, 0};
    std::size_t lo = 0, hi = all_->size();
    while (lo < hi) {
      const std::size_t mid = (lo + hi) / 2;
      if ((*all_)[mid]->back().first < id) lo = mid + 1;
      else hi = mid;
    }
    if (lo == all_->size()) return {lo, 0};
    const Piece& q = *(*all_)[lo];
    std::size_t a = 0, b = q.size();
    while (a < b) {
      const std::size_t mid = (a + b) / 2;
      if (q[mid].first < id) a = mid + 1;
      else b = mid;
    }
    return {lo, a};
  }
  Pieces& list() {
    if (!all_) all_ = std::make_shared<Pieces>();
    else if (all_.use_count() > 1) all_ = std::make_shared<Pieces>(*all_);
    return *all_;
  }
  Piece& own(std::size_t p) {
    auto& pieces = list();
    if (pieces[p].use_count() > 1) pieces[p] = std::make_shared<Piece>(*pieces[p]);
    return *pieces[p];
  }
  std::shared_ptr<Pieces> all_;
  std::size_t size_ = 0;
};

}  // namespace ak
