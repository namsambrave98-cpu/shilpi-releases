// The shape of an object. Most are kept as OpenCASCADE has them. Solids of flat faces and straight edges (walls,
// slabs, boxes, plates) can be kept as numbers instead (flat.hpp): then the exact solid is made when somebody asks
// for it, and goes again when nobody has used it for a while. It converts to a TopoDS_Shape by itself, so code that
// works on shapes need not know. Where many objects are gone through, fresh() leaves nothing behind.
#pragma once

#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>

#include <cstddef>
#include <memory>
#include <unordered_map>

namespace ak {

namespace flat {
class Solid;
}

class Shape {
 public:
  Shape() = default;
  Shape(const TopoDS_Shape& s) : exact_(s) {}

  // The exact shape. The reference is good as long as this object is, until the window's next picture (rest()).
  const TopoDS_Shape& get() const { return kept_ ? made() : exact_; }
  operator const TopoDS_Shape&() const { return get(); }
  // The same for one look: made anew when it is not there, and not kept.
  TopoDS_Shape fresh() const;
  TopoDS_Shape& edit();                  // to change it in place
  // Keeps it as numbers if it is of that kind. Cheap when it is not. True when it is kept so. The exact solid there
  // is stays until rest(), so that whoever has it finds the same one here; where a great many are read in and nobody
  // has them, `drop` lets go of it at once.
  bool settle(bool drop = false);
  const flat::Solid* flat() const { return kept_ ? numbers() : nullptr; }  // in its own place: see Location()
  Shape at(const TopLoc_Location& by) const;  // as Moved(), but it stays as it is kept
  // For another thread: the same numbers, and an exact solid of its own if it asks. What goes there together shares one
  // solid where the numbers are the same.
  struct Apart;
  Shape apart(Apart& together) const;
  std::size_t bytes() const;             // about what it takes in memory, as numbers; 0 when it is exact

  // One for all shapes that are the same but for where they stand.
  const void* key() const { return kept_ ? static_cast<const void*>(numbers()) : exact_.TShape().get(); }
  bool same(const Shape& o) const;

  // As on a TopoDS_Shape, without making one where the numbers say it.
  bool IsNull() const { return !kept_ && exact_.IsNull(); }
  void Nullify() { kept_.reset(), exact_.Nullify(); }
  TopAbs_ShapeEnum ShapeType() const { return kept_ ? TopAbs_SOLID : exact_.ShapeType(); }
  const TopLoc_Location& Location() const;
  TopAbs_Orientation Orientation() const;
  decltype(auto) TShape() const { return get().TShape(); }
  TopoDS_Shape Located(const TopLoc_Location& at) const { return get().Located(at); }
  TopoDS_Shape Moved(const TopLoc_Location& by) const { return get().Moved(by); }
  TopoDS_Shape Oriented(TopAbs_Orientation way) const { return get().Oriented(way); }
  TopoDS_Shape Reversed() const { return get().Reversed(); }
  bool IsSame(const TopoDS_Shape& o) const { return get().IsSame(o); }
  bool IsEqual(const TopoDS_Shape& o) const { return get().IsEqual(o); }
  bool IsPartner(const TopoDS_Shape& o) const { return get().IsPartner(o); }
  bool IsSame(const Shape& o) const { return kept_ && o.kept_ ? key() == o.key() && Location() == o.Location() : get().IsSame(o.get()); }
  bool IsEqual(const Shape& o) const { return same(o); }
  bool IsPartner(const Shape& o) const { return kept_ && o.kept_ ? key() == o.key() : get().IsPartner(o.get()); }
  bool Closed() const { return get().Closed(); }

  // While one of these is alive, solids that are one and the same in several places share their numbers: an import.
  class Alike {
   public:
    Alike();
    ~Alike();
    Alike(const Alike&) = delete;
  };
  // While another thread reads shapes of a document, rest() does nothing.
  class Reading {
   public:
    Reading();
    ~Reading();
    Reading(const Reading&) = delete;
  };
  // Lets go of exact solids that were made from numbers, the oldest first, until about `most` bytes of them are left.
  // Only where nothing holds a reference to one: the window calls it between two pictures.
  static void rest(std::size_t most = std::size_t(64) << 20);
  static std::size_t resting();          // about how many bytes of them there are

 private:
  struct Kept;
 public:
  struct Apart {
    std::unordered_map<const void*, std::shared_ptr<const Kept>> first;
  };
 private:
  const TopoDS_Shape& made() const;
  const flat::Solid* numbers() const;
  TopoDS_Shape exact_;
  std::shared_ptr<const Kept> kept_;
};

}  // namespace ak
