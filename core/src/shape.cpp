#include <akriti/shape.hpp>

#include <akriti/flat.hpp>

#include <TopoDS_Iterator.hxx>
#include <TopoDS_TShape.hxx>

#include <array>
#include <atomic>
#include <list>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>

namespace ak {

struct Shape::Kept {
  std::shared_ptr<const flat::Solid> numbers;
  TopLoc_Location at;
  TopAbs_Orientation way = TopAbs_FORWARD;
  bool apart = false;                    // another thread's own: it goes with its document, not with rest()
  std::shared_ptr<const Kept> first;     // there: the one that has the solid for all with these numbers
  // The exact solid while it is there. Written under a lock, read when `there` says so.
  mutable TopoDS_Shape shape;
  mutable std::atomic<bool> there{false};
  mutable std::optional<std::list<const Kept*>::iterator> listed;

  TopoDS_Shape placed(const TopoDS_Shape& solid) const { return solid.Oriented(way).Located(at); }
  TopoDS_Shape make() const { return placed(numbers->shape()); }
  const TopoDS_Shape& made() const;
  std::size_t weight() const { return numbers->bytes() * 25; }  // of the exact solid: 15 KB for a box
  ~Kept();
  void list() const {
    const std::lock_guard g(lock);
    listed = all.insert(all.end(), this);
    byShape[shape.TShape().get()].insert(this), byNumbers[numbers.get()].insert(this), bytes += weight();
  }
  void unlist() const {                  // under the lock
    all.erase(*listed), listed.reset(), bytes -= weight();
    const auto it = byShape.find(shape.TShape().get());
    if (it->second.erase(this), it->second.empty()) byShape.erase(it);
    const auto n = byNumbers.find(numbers.get());
    if (n->second.erase(this), n->second.empty()) byNumbers.erase(n);
  }
  bool wanted() const;                   // somebody else has it, or a part of it

  // The exact solids that were made, the oldest first, and what each was made from.
  static std::mutex lock;
  static std::list<const Kept*> all;
  static std::unordered_map<const void*, std::set<const Kept*>> byShape, byNumbers;
  static std::size_t bytes;
};
std::mutex Shape::Kept::lock;
std::list<const Shape::Kept*> Shape::Kept::all;
std::unordered_map<const void*, std::set<const Shape::Kept*>> Shape::Kept::byShape, Shape::Kept::byNumbers;
std::size_t Shape::Kept::bytes = 0;

Shape::Kept::~Kept() {
  if (!there.load(std::memory_order_acquire) || apart) return;
  const std::lock_guard g(lock);
  if (listed) unlist();
}

bool Shape::Kept::wanted() const {
  // Uses at several places of one solid that is there for all of them.
  const auto& here = byShape.at(shape.TShape().get());
  if (std::size_t(shape.TShape()->GetRefCount()) > here.size()) return true;
  for (TopoDS_Iterator shells(shape, false, false); shells.More(); shells.Next()) {
    if (shells.Value().TShape()->GetRefCount() > 2) return true;  // the solid and the iterator
    for (TopoDS_Iterator faces(shells.Value(), false, false); faces.More(); faces.Next())
      if (faces.Value().TShape()->GetRefCount() > 2) return true;
  }
  return false;
}

namespace {

using AlikeMap = std::unordered_map<const void*, std::pair<TopoDS_Shape, std::shared_ptr<const flat::Solid>>>;  // the shape keeps the address taken
thread_local AlikeMap* gAlike = nullptr;
std::atomic<int> gReading{0};

std::mutex& lockFor(const void* p) {
  static std::array<std::mutex, 64> locks;
  return locks[(reinterpret_cast<std::uintptr_t>(p) >> 6) % locks.size()];
}

}  // namespace

const flat::Solid* Shape::numbers() const { return kept_->numbers.get(); }

bool Shape::same(const Shape& o) const {
  if (kept_ && o.kept_) return kept_ == o.kept_ || (key() == o.key() && kept_->way == o.kept_->way && kept_->at == o.kept_->at);
  return get().IsEqual(o.get());
}

const TopoDS_Shape& Shape::made() const { return kept_->made(); }

const TopoDS_Shape& Shape::Kept::made() const {
  if (there.load(std::memory_order_acquire)) return shape;
  TopoDS_Shape one;
  if (first) one = first->made();        // before our own lock: theirs may be the same one
  {
    const std::lock_guard g(lockFor(this));
    if (there.load(std::memory_order_relaxed)) return shape;
    // One solid for all that are the same but for their place, as long as it is there: exports write it once.
    if (!first && !apart) {
      const std::lock_guard all(lock);
      if (const auto it = byNumbers.find(numbers.get()); it != byNumbers.end()) one = (*it->second.begin())->shape;
    }
    shape = one.IsNull() ? make() : placed(one);
    there.store(true, std::memory_order_release);
  }
  if (!apart) list();
  return shape;
}

TopoDS_Shape Shape::fresh() const {
  if (!kept_) return exact_;
  return kept_->there.load(std::memory_order_acquire) ? kept_->shape : kept_->make();
}

TopoDS_Shape& Shape::edit() {
  if (kept_) exact_ = get(), kept_.reset();
  return exact_;
}

bool Shape::settle(bool drop) {
  if (kept_) return true;
  if (exact_.IsNull() || exact_.ShapeType() != TopAbs_SOLID) return false;
  const TopoDS_Shape own = exact_.Located(TopLoc_Location()).Oriented(TopAbs_FORWARD);
  if (exact_.Orientation() != TopAbs_FORWARD && exact_.Orientation() != TopAbs_REVERSED) return false;
  std::shared_ptr<const flat::Solid> numbers;
  if (gAlike) {
    auto [it, fresh] = gAlike->try_emplace(own.TShape().get());
    if (fresh) it->second = {own, flat::Solid::of(own)};
    numbers = it->second.second;
  } else {
    // One that came from numbers and was only put somewhere else goes back to the same ones.
    {
      const std::lock_guard g(Kept::lock);
      if (const auto it = Kept::byShape.find(own.TShape().get()); it != Kept::byShape.end()) numbers = (*it->second.begin())->numbers;
    }
    if (!numbers) numbers = flat::Solid::of(own);
  }
  if (!numbers) return false;
  auto k = std::make_shared<Kept>();
  k->numbers = std::move(numbers), k->at = exact_.Location(), k->way = exact_.Orientation();
  if (!drop) k->shape = exact_, k->there.store(true, std::memory_order_release), k->list();
  kept_ = std::move(k);
  exact_.Nullify();
  return true;
}

std::size_t Shape::bytes() const { return kept_ ? sizeof(Kept) + numbers()->bytes() : 0; }
const TopLoc_Location& Shape::Location() const { return kept_ ? kept_->at : exact_.Location(); }
TopAbs_Orientation Shape::Orientation() const { return kept_ ? kept_->way : exact_.Orientation(); }

Shape::Alike::Alike() {
  if (!gAlike) gAlike = new AlikeMap;
  else gAlike->try_emplace(this);  // an inner one: the outer one goes on
}
Shape::Alike::~Alike() {
  if (gAlike->erase(this)) return;
  delete std::exchange(gAlike, nullptr);
}
Shape::Reading::Reading() { ++gReading; }
Shape::Reading::~Reading() { --gReading; }

Shape Shape::at(const TopLoc_Location& by) const {
  if (!kept_) return exact_.Moved(by);
  auto k = std::make_shared<Kept>();
  k->numbers = kept_->numbers, k->at = by * kept_->at, k->way = kept_->way;
  Shape s;
  s.kept_ = std::move(k);
  return s;
}

Shape Shape::apart(Apart& together) const {
  if (!kept_) return *this;
  auto k = std::make_shared<Kept>();
  k->numbers = kept_->numbers, k->at = kept_->at, k->way = kept_->way, k->apart = true;
  auto& first = together.first[k->numbers.get()];
  if (first) k->first = first;
  else first = k;
  Shape s;
  s.kept_ = std::move(k);
  return s;
}

void Shape::rest(std::size_t most) {
  if (gReading) return;
  const std::lock_guard g(Kept::lock);
  // Where most of them are in use, looking at each every time would be for nothing.
  static std::size_t left = 0;
  static int looked = 0;
  if (most && Kept::bytes > most && Kept::bytes <= left + left / 8 && ++looked % 20) return;
  for (auto it = Kept::all.begin(); it != Kept::all.end() && Kept::bytes > most;) {
    const Kept& k = **it;
    // One that somebody else has too would not go away, and must stay the same for them.
    ++it;
    if (k.wanted()) continue;
    k.unlist();
    k.there.store(false, std::memory_order_release);
    k.shape.Nullify();
  }
  left = Kept::bytes;
}

std::size_t Shape::resting() {
  const std::lock_guard g(Kept::lock);
  return Kept::bytes;
}

}  // namespace ak
