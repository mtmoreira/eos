// gui: the GUI's shared selection model (L6 interface, Qt-free).
//
// One selection for the whole window (GUI refactor design
// section 5): every view publishes the object it selected and
// every view consumes the kinds it can show, so the hierarchy
// tree, the schematic, the layout canvas, the issues list, and
// the analysis window all agree on what is selected. Instance
// selection is hierarchy selection: publishing an instance also
// moves the HierarchyModel's selection (SessionView keeps the
// two in step). Net, pin, gate, and region selections live only
// here: they have no tree node. The model is plain data plus a
// Clear, mutated only by SessionView paths; it is not parsed
// from a payload.
#ifndef EOS_UI_SELECTION_H_
#define EOS_UI_SELECTION_H_

#include <cstdint>
#include <string>

namespace eos::ui {

// The shared selection. `path` is the hierarchy path for the
// instance and gate kinds; `target` is the gate, net, or pin
// name inside the path, when any; `net` is the net name for
// the net and region kinds; the bbox is in DBU for the region
// kind and zero otherwise. `revision` increments on every
// change, so a consumer can tell a re-publication of the same
// object from no change at all.
struct Selection {
  enum class Kind { kNone, kInstance, kNet, kPin, kGate, kIssueRegion };
  Kind kind = Kind::kNone;
  std::string path;
  std::string target;
  std::string net;
  int x1 = 0;
  int y1 = 0;
  int x2 = 0;
  int y2 = 0;
  std::uint64_t revision = 0;

  bool Empty() const { return kind == Kind::kNone; }
};

class SelectionModel {
 public:
  const Selection& Current() const { return current_; }
  bool Empty() const { return current_.Empty(); }

  // Publications. Each replaces the selection whole and
  // increments the revision, even when the same object is
  // published twice: a repeated locate is a new event, and
  // consumers re-center on it.
  void SelectInstance(const std::string& path);
  void SelectGate(const std::string& path, const std::string& target);
  void SelectNet(const std::string& net);
  void SelectPin(const std::string& path, const std::string& pin);
  void SelectRegion(const std::string& net, int x1, int y1, int x2,
                    int y2);
  void Clear();

 private:
  Selection current_;
};

}  // namespace eos::ui

#endif  // EOS_UI_SELECTION_H_
