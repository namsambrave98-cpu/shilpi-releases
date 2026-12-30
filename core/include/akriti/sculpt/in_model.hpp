// A sculpt and the model it belongs to, side by side. The mesh being sculpted stays an object of the
// document: `keep` writes the work so far into it without ending anything, and `follow` takes over what
// somebody else (a script of an AI, a command, Undo) did to that object, as one more undo step of the
// sculpt. So nothing has to end the sculpt before the model is read, saved or changed.
//
// All sculpting between two changes by others is one undo step of the document, "Sculpt".
#pragma once

#include <akriti/document.hpp>
#include <akriti/sculpt/bridge.hpp>
#include <akriti/sculpt/session.hpp>

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ak::sculpt {

class InModel {
 public:
  // Several meshes are sculpted as one; the first receives the result. Throws when there is no mesh.
  InModel(const Document& doc, std::vector<ObjectId> ids);

  Session& session() { return *session_; }
  const Session& session() const { return *session_; }
  const Vec3& origin() const { return origin_; }
  ObjectId id() const { return ids_.front(); }
  const std::vector<ObjectId>& ids() const { return ids_; }      // the objects it stands for now

  // Where symmetry mirrors, beside `origin`: the middle of the mesh as it was begun. It goes along when others
  // move, turn or size the mesh. Ask as a stroke begins: what was undone before it is forgotten then.
  V3 middle();

  // Is there sculpting that the document does not hold yet?
  bool behind() const { return session_->edits() != keptEdits_; }
  // Writes it. True when the document holds all of it; false while a stroke or a transaction is under way.
  bool keep(Document& doc);

  enum class Followed {
    Same,      // nobody touched the object
    Taken,     // its new shape is in the sculpt now
    Gone,      // it is not there any more, or no mesh any more
  };
  Followed follow(const Document& doc);

  // Steps back through strokes and through what others did to the document meanwhile, newest first.
  // `said`: what was taken back when it was not a stroke. False: nothing to undo or redo here.
  bool undo(Document& doc, std::string* said = nullptr);
  bool redo(Document& doc, std::string* said = nullptr);

  // ---- leaving and coming back
  // Sculpting begins, or goes on after a rest. False: the object was given other faces meanwhile, or is
  // gone, so this sculpt cannot go on with it and a new one has to be begun.
  bool enter(const Document& doc);
  // Everything since the last `enter` is taken out of the document again, as an undo step of its own.
  // Nothing is lost by it: Undo in the document brings the sculpted mesh back. False: nothing was done.
  bool discard(Document& doc);

 private:
  struct Mark {                       // a change by others, among the strokes
    std::uint64_t from, to;           // the document's last undo step before it and after it
    std::size_t before, after;        // where the sculpt's own undo stood
    bool clean = true;                // the document held all of the sculpt when it came
    std::uint64_t made = 0;           // once it was undone: Session::made() then
  };
  Mesh written() const;               // the work so far, for the document
  bool onlyMoved(const MeshPtr& now, std::vector<V3>* to) const;  // the same faces: where its points are then
  void rebase(const MeshPtr& now);    // their mesh is the one points are moved on from now on
  void agree(const Document& doc, bool alike = true);  // this is how the document has it now
  void take(const MeshPtr& now);
  void shift(const std::vector<V3>& to);

  std::unique_ptr<Session> session_;
  Vec3 origin_;
  std::vector<ObjectId> ids_;
  MeshPtr original_;                  // of the only mesh: where no faces changed, only its points move
  TriMesh before_;
  std::vector<int> pointOf_;

  std::uint64_t keptEdits_ = 0;       // Session::edits() as the document has it
  std::vector<std::uint64_t> revisions_;
  TopoDS_Shape keptShape_;
  MeshPtr keptMesh_;
  std::uint64_t content_ = 0, top_ = 0;  // the document's counter and last undo step as last seen
  std::uint64_t visit_ = 0;           // the last undo step when this visit began
  std::set<std::uint64_t> own_;       // the undo steps that hold nothing but sculpting
  std::vector<Mark> marks_, undone_;
  std::vector<std::pair<std::size_t, V3>> middles_;   // from this step of the sculpt on, the middle is here

  std::vector<ObjectPtr> entry_;      // the objects as they were at `enter`
  bool discarded_ = false;
};

}  // namespace ak::sculpt
